/* A save made in a room, off a save point (game_save.h PC_SAVE_PLACE_ROOM): offering it, its row in the lists, and where a load
 * puts Ashley. Compiled with the game headers (battle builds): save_place.c. */
#ifndef ROOD_SAVE_PLACE_H
#define ROOD_SAVE_PLACE_H
#include "game_save.h"
#include "ui/menu_ext.h"
#ifdef __cplusplus
extern "C" {
#endif

/* The lists' location for such a save: past the save points (1..63) and the containers (0x40..0x5F), so its picture is the
 * game's own for a place it has none of. */
enum { PC_SAVE_LOCATION_ROOM = 0x7F };

/* DATA > Save away from a save point: 1 while a plugin offers it (registry kind menu.data_save). enabled: the plugin and
 * pc_save_safe_field both allow it now; reason: the plugin's words when not. */
int pc_save_anywhere_status(pc_ext_status* out);
int pc_save_anywhere_ok(void); /* off a save point, offered and enabled */

enum { PC_SAVE_ROOM_TEXT = 64, PC_SAVE_AUTO_TEXT = 16 }; /* the caller's bytes: a label drawn is nothing a save state keeps */
/* A room's name in the game's text encoding, in `text`, which it returns. */
const unsigned char* pc_save_room_text(int zone, int room, unsigned char text[PC_SAVE_ROOM_TEXT]);

enum { PC_SAVE_AUTO_TEXT_X = -40 }; /* from the row's left edge, over its picture */
/* An autosave's mark in its row, in place of "NO." and the number: "Auto 1", in `text`; NULL: not an autosave's file. */
const unsigned char* pc_save_auto_text(int file, unsigned char text[PC_SAVE_AUTO_TEXT]);
/* What the save menus say of a save that could not be written over another, in the game's text; returns text. */
enum { PC_SAVE_FAILED_TEXT = 64 };
char* pc_save_overwrite_failed_text(char text[PC_SAVE_FAILED_TEXT]);

/* A load: which way Ashley looked, kept until his room is up (pc_game_save_apply_state, room_warp.c). */
void pc_save_place_stage(const pc_saved_place* place);
void pc_save_place_apply(void);

#ifdef __cplusplus
}
#endif
#endif
