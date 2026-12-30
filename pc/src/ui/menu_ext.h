/* What plugins add to the bag's menus and the loot, as the C menus see it (pc/docs/Extensions.md, "Menu extensions"):
 *   - item actions (registry kind menu.item_action): a row of the Items menus' action list (MENU3's Items menu, MENUB's
 *     Organize inventory, the modern Items screen and the Loot screen's bag panel);
 *   - Organize rows (menu.loot_organize): a row of the loot's Organize menu for a loot row the bag has no room for;
 *   - the Take all hook (menu.take_all_hook): asked when Take all would leave rows behind.
 *   - saving off a save point (menu.data_save): whether DATA > Save is offered there, and why not (save_place.h).
 * A plugin's entries are data (a label, a help line, the query and the action as functions in its own Lua); the core
 * lists them, asks their queries and runs their actions through a provider the Lua host sets (lua_api_menu_ext.cpp).
 * Without one (no plugin registered anything, or no Lua) every call below says "nothing", and the menus are the
 * original's. What an action does goes through the core's named effects (menu_effects.h): the plugin asks, the core
 * validates and executes with the game's own logic. Every call is on the game thread. */
#ifndef ROOD_UI_MENU_EXT_H
#define ROOD_UI_MENU_EXT_H

#ifdef __cplusplus
extern "C" {
#endif

/* At most this many plugin rows in an item action list (the classic menu has six rows, the original's own take up to four), and in
 * Organize (the classic menu has one free slot). One answer about saving. */
enum { PC_EXT_MAX = 2, PC_EXT_ORGANIZE_MAX = 1, PC_EXT_DATA_SAVE_MAX = 1 };

/* The surfaces a plugin's rows can appear on. */
enum { PC_EXT_ITEM, PC_EXT_ORGANIZE, PC_EXT_DATA_SAVE };

typedef struct {
    char id[64];    /* "<plugin id>/<name>" */
    char label[40]; /* UTF-8 */
    char help[96];  /* UTF-8: the information line while it is enabled */
    char after[40]; /* the first core row it asks to follow ("core/sort"), "" none */
} pc_ext_def;

typedef struct {
    int enabled;
    char reason[96]; /* UTF-8: why not (the information line while greyed) */
} pc_ext_status;

typedef struct {
    int category; /* 0..6: weapon, blade, grip, shield, armor, gem, misc (the container's order) */
    int index;    /* the bag's slot (item actions), the loot's record (Organize, Take all), 0-based */
} pc_ext_ref;

/* The Lua host's side (NULL members: nothing). `loot` is the loot's own inventory (MENUB's _inventory) while the call is about
 * a loot row; NULL for the bag. */
typedef struct {
    int (*defs)(int surface, pc_ext_def* out, int max);                  /* the rows in order, at most max */
    int (*state)(int surface, const char* id, const void* loot, pc_ext_ref ref, pc_ext_status* out); /* 1: listed */
    int (*run)(int surface, const char* id, const void* loot, pc_ext_ref ref); /* effects the core executed (> 0: it did something) */
    /* Take all's hook: 1 when it wants to ask, with its question (UTF-8; "\n" breaks a line of the classic box) */
    int (*take_all_ask)(const void* loot, const pc_ext_ref* left, int count, char* question, int size);
    /* Yes: the hook acts on the rows left behind; stored[k] is set for those the core moved to the container */
    void (*take_all_apply)(const void* loot, const pc_ext_ref* left, int count, unsigned char* stored);
} pc_ext_provider;

const pc_ext_provider* pc_ext_host_provider(void); /* the Lua host's (lua_api_menu_ext.cpp) */

/* The wrappers the menus call. defs: the registered rows of the surface (capped at the surface's maximum). */
int pc_ext_defs(int surface, pc_ext_def* out, int max);
int pc_ext_state(int surface, const char* id, const void* loot, int category, int index, pc_ext_status* out);
int pc_ext_run(int surface, const char* id, const void* loot, int category, int index);
int pc_ext_take_all_ask(const void* loot, const pc_ext_ref* left, int count, char* question, int size);
void pc_ext_take_all_apply(const void* loot, const pc_ext_ref* left, int count, unsigned char* stored);

/* Where a row goes among the core's rows: after the core row `after` names ("core/sort": the core ids are the original's rows,
 * listed in `core_ids`), else at the end. Returns the index to insert at, 0..count. */
int pc_ext_place(const char* after, const char* const* core_ids, int count);

/* The words in the game's text encoding for the classic menus (static buffers, valid until exit, aligned for the game's copies):
 * `slot` 0..PC_EXT_MAX-1 picks the buffer. The label in capitals as the game's menus are, with the action lists' indent when
 * `indent`; the help line (UTF-8 in); a question, its lines broken by the game's newline code. */
char* pc_ext_classic_label(int slot, const char* label, int indent);
char* pc_ext_classic_help(int slot, const char* text);
char* pc_ext_classic_question(const char* text);

#ifdef __cplusplus
}
#endif
#endif
