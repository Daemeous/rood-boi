/* Sending the bag's items to the journey's container from the menus (the Items screen, the loot's inventory): the resident store
 * (container_store.h) and the move (container_move.h), with the words the menus show. The game build only.
 *
 * The container is the journey's, held while the game plays (container_resident.h): items sent go into it, and every save writes
 * it. When the game holds none (pc_resident_get is NULL) nothing can be sent: PC_MOVE_NO_STORE. */
#ifndef ROOD_UI_STORAGE_SEND_H
#define ROOD_UI_STORAGE_SEND_H

#ifdef __cplusplus
extern "C" {
#endif

/* Whether the optional extras are on (setting qol_storage_anywhere, default off): Send to storage in the Items menu and loot, and
 * Take all's overflow question. Off, those menus are the original's. */
int pc_storage_extras(void);

/* Whether the bag's item `slot` (0-based) of `category` (0..6: weapon, blade, grip, shield, armor, gem, misc) can go: PC_MOVE_OK or
 * the reason (container_move.h). A misc stack goes whole. */
int pc_storage_can_send(int category, int slot);
/* Sends it: the item leaves the bag (records keep their slots, the display order closes up) and is whole in the container, which
 * the settings' containerEmpty then says. Returns PC_MOVE_OK or the reason, nothing changed. */
int pc_storage_send(int category, int slot);

/* The words (UTF-8, PC-authored: the disc has none): the action's label and description, and why it cannot be done. */
const char* pc_storage_label(void);
const char* pc_storage_help(void);
const char* pc_storage_reason(int reason);

/* The same in the game's text encoding for the classic action list (static buffers, valid until exit, aligned for the game's copies):
 * label and description for `reason` (PC_MOVE_OK: the action's own description, else why not). */
void pc_storage_action_text(int reason, char** label, char** help);
/* The label alone, without the action lists' indent: for a menu item of its own (the loot's Organize rows). */
char* pc_storage_menu_label(void);

#ifdef __cplusplus
}
#endif
#endif
