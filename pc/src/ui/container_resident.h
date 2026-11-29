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
/* a save was loaded and applied (port 0/1, file 1..5: the card's file BASLUS-01040VAG<file>); `section` is its decoded
 * container section (the load itself reads only the first 0x2000 bytes: the caller reads the whole file): the sidecar
 * when it matches, else the card's records imported */
void pc_resident_loaded(int port, int file, const void* section);
/* nothing is known of the journey's container (a load that could not read it): saves carry the old slot's */
void pc_resident_invalidate(void);
/* the store while it belongs to the journey, else NULL */
pc_store* pc_resident_get(void);
/* a save is being packaged: the store to write into the image (what the container menu staged, else the journey's;
 * NULL: carry the old slot's), then the card section filled from it (the window the card's arrays hold; the rest goes
 * to the sidecar), and after the package's generation is set, re-key */
pc_store* pc_resident_save_begin(void);
void pc_resident_save_fill(pc_store* s, void* section);
void pc_resident_rekey(void);
/* the save file (port, file) was written and verified: what was staged becomes the journey's container, and the
 * file's sidecar is written against the section pc_resident_save_fill packaged (the image on its way to the card is
 * enciphered by then) */
void pc_resident_saved(int port, int file);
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
/* where a save file's sidecar lives (memory_card.c): next to the card image; 0 when not a card slot */
int pc_memory_card_sidecar_path(int port, int file, char* out, int size);
/* bytes of save file `file` of the card in `port` from `offset`, as the card holds them (enciphered); the count read */
int pc_memory_card_read_file(int port, int file, unsigned offset, void* buf, unsigned size);

#ifdef __cplusplus
}
#endif
#endif
