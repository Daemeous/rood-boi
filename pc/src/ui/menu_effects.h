/* The core's named effects a plugin may request from a menu action (pc/docs/Extensions.md, "Menu extensions"; rood.game.effect):
 * the plugin asks, the core validates and executes with the game's own logic, so a save stays valid whatever a plugin does. Each
 * takes a category (0..6: weapon, blade, grip, shield, armor, gem, misc) and an index:
 *   "container.store_bag_item"  {category, slot}    the bag's item (a weapon with its blade, grip and gems, a shield with its
 *                                                   gems, a misc stack whole) into the journey's resident container
 *   "container.store_loot_row"  {category, record}  a loot row (the loot's own inventory, set by the menu while it asks) into
 *                                                   the container, the loot's records left as Take leaves them; the menu claims
 *                                                   the row when it was stored
 * The container is the journey's, held while the game plays (container_resident.h): every save writes it. The game build only. */
#ifndef ROOD_UI_MENU_EFFECTS_H
#define ROOD_UI_MENU_EFFECTS_H

#ifdef __cplusplus
extern "C" {
#endif

#define PC_EFFECT_UNKNOWN (-1)

/* The loot's own inventory while a loot menu asks or runs a plugin's hook; NULL otherwise (the loot effects refuse then). */
void pc_effect_loot_session(const void* loot_inventory);

/* Whether it can be done now, changing nothing: PC_MOVE_OK (container_move.h) or the reason; PC_EFFECT_UNKNOWN: no such effect. */
int pc_effect_check(const char* name, int category, int index);
/* Does it: the same result, nothing changed unless PC_MOVE_OK. */
int pc_effect_run(const char* name, int category, int index);
/* The result as the word a plugin reads ("ok", "full", "no_item", "assembled", "equipped", "no_store", "key"). */
const char* pc_effect_code(int result);

/* Effects that succeeded since the last reset (a menu action's result), and the loot rows among them (the menu claims those). */
void pc_effect_reset(void);
int pc_effect_done(void);
int pc_effect_loot_stored(int category, int record);

/* The bag's item into the container as the effect does (the RPC resident's test hook). */
int pc_effect_store_bag_item(int category, int slot);

#ifdef __cplusplus
}
#endif
#endif
