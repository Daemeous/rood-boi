/* The resident container as the game uses it (MENU7's save and load, TITLE's new game and load, the
 * save room's container menu): the one store (container_store.h) tied to the journey being played, with the
 * glue the game's code calls. Game build only (it reads vs_main_settings).
 *
 * The store, what the container menu staged and its working containers are statics of the game's own units (the
 * rood_state sections: a save state and a rewind save and restore them with the journey). The store also carries a key
 * (vs_main_settings.saveFileGeneration and slotState at the last time it was loaded, saved or edited):
 * pc_resident_get returns it only while the game's settings still match, so a store that is not this journey's
 * (a load that could not read it, the RPC's invalidate) is never offered; the container menu then reads the save
 * file it just loaded (pc_resident_loaded). */
#ifndef ROOD_UI_CONTAINER_RESIDENT_H
#define ROOD_UI_CONTAINER_RESIDENT_H

#include "container_store.h"

#ifdef __cplusplus
extern "C" {
#endif

/* the container menu's working containers, the one block (vs_menu_inventoryStorage points here while the menu runs; MENU7 clears
 * it when the menu opens) */
vs_menu_inventoryStorage_t* pc_resident_working_storage(void);
/* a new journey: an empty container (TITLE _initEnvironment) */
void pc_resident_new_game(void);
/* Apply the validated native container, or build it from the narrow records
 * when the document has no extended storage. */
void pc_resident_loaded(const pc_store* storage, const void* fallback);
/* nothing is known of the journey's container (tests: the RPC's): the menus look for its save, and warn without one */
void pc_resident_invalidate(void);
/* the store while it belongs to the journey, else NULL */
pc_store* pc_resident_get(void);
/* The staged container takes precedence during save. Commit it to the
 * journey after the document has been published. */
pc_store* pc_resident_save_begin(void);
void pc_resident_rekey(void);
void pc_resident_saved(void);
/* the container menu opens: the store as a working container (data and its display order, both may be the menu's):
 * 1 done, 0 the store does not belong to the journey (the caller loads it from the file: pc_resident_loaded) */
int pc_resident_open(void* data, void* indices);
/* the menu produced this working container: it is the container the next save carries (staged: the journey's own
 * is unchanged until that save is verified, so leaving the menu without saving loses nothing) */
void pc_resident_stage(const void* data, const void* indices);
/* the menu was left without saving: what it staged is dropped */
void pc_resident_abandon(void);
/* what the menu staged, or NULL (the RPC resident reports it) */
pc_store* pc_resident_staged(void);
#ifdef __cplusplus
}
#endif
#endif
