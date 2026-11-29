/* Loot to the journey's container: what the Loot screen (MENUB's menu and the modern screen) sends to storage when the bag has no room
 * for a row (Organize > Send to storage, and Take all when it would leave rows behind: it asks first). The loot's own inventory
 * (MENUB's _inventory, laid out as the bag) holds the row's records; a copy of it is what the move API (container_move.h) empties,
 * so the loot's records stay as Take leaves them (a claimed row is only taken off the list). The game build only. */
#ifndef ROOD_UI_LOOT_STORAGE_H
#define ROOD_UI_LOOT_STORAGE_H

#ifdef __cplusplus
extern "C" {
#endif


/* Whether row `index` (0-based record) of `category` in the loot's inventory can be stored: PC_MOVE_OK or the reason (container_move.h;
 * PC_MOVE_NO_STORE when the game holds no container for the journey, PC_MOVE_KEY for a key or sigil). */
int pc_loot_can_store(const void* loot_inventory, int category, int index);
/* Stores it (the item with its parts, a misc stack whole): PC_MOVE_OK, or the reason with nothing changed. */
int pc_loot_store(const void* loot_inventory, int category, int index);

/* The Take all question in the game's text encoding (classic menus), PC-authored: a static buffer, valid until exit, aligned for the
 * game's copies. */
void pc_loot_overflow_text(char** question);

/* UTF-8 (the modern screen). */
const char* pc_loot_overflow_question(void);

#ifdef __cplusplus
}
#endif
#endif
