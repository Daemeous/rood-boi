/* The core's named effects a plugin may request from a menu action (pc/docs/Extensions.md, "Menu extensions"; rood.game.effect):
 * the plugin asks, the core validates and executes with the game's own logic, so a save stays valid whatever a plugin does. Each
 * takes a category (0..6: weapon, blade, grip, shield, armor, gem, misc) and an index:
 *   "container.store_bag_item"  {category, slot}    the bag's item (a weapon with its blade, grip and gems, a shield with its
 *                                                   gems, a misc stack whole) into the journey's resident container
 *   "container.store_loot_row"  {category, record}  a loot row (the loot's own inventory, set by the menu while it asks) into
 *                                                   the container, the loot's records left as Take leaves them; the menu claims
 *                                                   the row when it was stored
 * and the workshop's steps (pc_effect_args: the route runner of rood.crafting does one a tick, retrying on "busy"):
 *   "workshop.combine"          {category 1|3|4, index, second}   two records of blades, shields or armor combined (MENUC's Yes)
 *   "container.fetch"           {category, index}  a stored item into the bag (a stored weapon whole: its blade, grip and gems)
 *   "workshop.assemble"         {index: blade, second: grip, gems}  a weapon assembled from a blade and a grip (the name blank: the blade's)
 *   "equip.weapon"              {index}            the weapon equipped (the Equipment screen's own step)
 * and, at any time (it only asks: save_auto.h):
 *   "save.auto"                 {slots: 1..20}     an autosave of this room among that many files, once the game can be saved; 0: none
 * The container is the journey's, held while the game plays (container_resident.h): every save writes it. The game build only. */
#ifndef ROOD_UI_MENU_EFFECTS_H
#define ROOD_UI_MENU_EFFECTS_H

#ifdef __cplusplus
extern "C" {
#endif

#define PC_EFFECT_UNKNOWN (-1)

/* Results beyond container_move.h's PC_MOVE_*: a refusal changes nothing. */
enum {
    PC_EFFECT_BUSY = 16,         /* a model reload runs (or the worn weapon / shield cannot reload now): retry */
    PC_EFFECT_MATERIAL = 17,     /* a record's material is not one this workshop works */
    PC_EFFECT_NO_COMBINE = 18,   /* no recipe for the pair (or an accessory, or fewer than two of the kind) */
    PC_EFFECT_NOT_WORKSHOP = 19, /* not in a workshop */
    PC_EFFECT_NO_FIT = 20,       /* the grip does not fit the blade */
    PC_EFFECT_REFUSED = 21       /* the bag is locked or the game cannot take it now */
};

/* An effect's arguments: category (the container's: 0..6), index the record (or the store's item, 0-based), second the second
 * record, gems packed as PC_UI_REQ_WS_ASSEMBLE (a gem record + 1 per byte). */
typedef struct {
    int category, index, second, gems;
} pc_effect_args;

/* The loot's own inventory while a loot menu asks or runs a plugin's hook; NULL otherwise (the loot effects refuse then). */
void pc_effect_loot_session(const void* loot_inventory);

/* Whether it can be done now, changing nothing: PC_MOVE_OK (container_move.h) or the reason; PC_EFFECT_UNKNOWN: no such effect. */
int pc_effect_check(const char* name, int category, int index);
/* Does it: the same result, nothing changed unless PC_MOVE_OK. */
int pc_effect_run(const char* name, int category, int index);
/* The same with the whole argument set (the two above wrap these). */
int pc_effect_check_args(const char* name, const pc_effect_args* a);
int pc_effect_run_args(const char* name, const pc_effect_args* a);
/* The result as the word a plugin reads ("ok", "full", "no_item", "assembled", "equipped", "no_store", "key", "busy", "material",
 * "no_combine", "not_workshop", "no_fit", "refused"). */
const char* pc_effect_code(int result);

/* Effects that succeeded since the last reset (a menu action's result), and the loot rows among them (the menu claims those). */
void pc_effect_reset(void);
int pc_effect_done(void);
int pc_effect_loot_stored(int category, int record);

/* The bag's item into the container as the effect does (the RPC resident's test hook). */
int pc_effect_store_bag_item(int category, int slot);

/* The workshop's steps (workshop_bridge.c, the commits MENUC's states run and the modern Workshop tab calls): category 1 blades, 3
 * shields, 4 armor, records 0-based; the check changes nothing, the commit checks and does. PC_MOVE_OK or the reason. */
int pc_workshop_check_combine(int category, int a, int b);
int pc_workshop_commit_combine(int category, int a, int b);
int pc_workshop_check_assemble(int blade, int grip, int gems);
int pc_workshop_commit_assemble(int blade, int grip, int gems);
/* equip_bridge.c: the Equipment screen's weapon equip (the weapon's record, 0-based), without the screen: PC_MOVE_OK or the reason. */
int pc_ui_equip_weapon_check(int weapon);
int pc_ui_equip_weapon_apply(int weapon);

#ifdef __cplusplus
}
#endif
#endif
