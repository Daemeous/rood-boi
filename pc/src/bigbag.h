/* The bigger bag's second half in saves (VS_BIG_INVENTORY on the PC; the bag itself: big_inventory.c,
 * mod/inventory.h).
 *
 * A save's bag holds the first half (the original layout). The second half goes to two places:
 *   - the end of the save's storage container (the resident store, ui/container_store.h): appended
 *     after the player's own items when the save is made, so a build without the bigger bag finds
 *     them in its storage and nothing is lost (the revert). The store's capacity for the player is
 *     lowered by the second half's size (pc_bigbag_reserve), so there is always room for it;
 *   - a file next to the card, `<card>.bigbag<N>` for save file N (with native saves `BASLUS-01040VAG<N>.bigbag` beside the .rsav): the same items with the bag slots
 *     they came from, and a digest of the save file as it was written. It says which of the store's
 *     last items are the bag's, and it is the backup: when the store does not hold them (an upstream
 *     change to the store or its sidecar), they are restored from it.
 * Loading a save whose file matches the digest takes the store's last items back into the bag (or
 * restores them from the file). A save written since by another build does not match: its storage
 * keeps whatever it holds, the bag's old second half included, and nothing is doubled.
 *
 * Pure C, no game types: the host side (bigbag_file.c) reads and writes files. */
#ifndef ROOD_BIGBAG_H
#define ROOD_BIGBAG_H

#include "ui/container_store.h"

#ifdef __cplusplus
extern "C" {
#endif

/* the store's categories 0..5 (weapon, blade, grip, shield, armor, gem); the most items of one in the second half */
enum { PC_BIGBAG_CATEGORIES = 6, PC_BIGBAG_MAX = 48, PC_BIGBAG_VERSION = 1 };

typedef struct {
    int count[PC_BIGBAG_CATEGORIES];
    /* the store's form of each item; its references (ref, parent) are 1-based positions within this list */
    pc_store_item item[PC_BIGBAG_CATEGORIES][PC_BIGBAG_MAX];
    int slot[PC_BIGBAG_CATEGORIES][PC_BIGBAG_MAX]; /* the bag slot it came from (0-based) */
    int in_store;                                  /* the items were appended to the save's store */
    unsigned long long save_digest;                /* FNV-1a 64 of the JSON save file's bytes */
} pc_bigbag;

/* ---- host (bigbag_file.c) ---- */
/* beside the save: `<folder>/BASLUS-01040VAG<file>.bigbag`; 0 when none */
int pc_bigbag_path(int port, int file, char* out, int size);
/* the save file's digest (FNV-1a 64 of the JSON file's bytes); *ok 0 when it cannot be read */
unsigned long long pc_bigbag_save_digest(int port, int file, int* ok);
/* the same of the game bytes of the RSAV file the JSON was converted from (bag files written before the JSON
 * saves name those); *ok 0 when there is none */
unsigned long long pc_bigbag_legacy_digest(int port, int file, int* ok);
/* 1 written (atomically) */
int pc_bigbag_write(const char* path, const pc_bigbag* b);
/* 1 read, 0 no file, -1 damaged or another version */
int pc_bigbag_read(const char* path, pc_bigbag* b);
/* An autosave's bag file: what it carries is held here until the writer's thread (autosave_writer.c) has written save
 * `file`, then written against it. Host memory: a save state put back meanwhile does not change it. */
void pc_bigbag_auto_hold(const pc_bigbag* b);
void pc_bigbag_auto_saved(int file);
/* a store the save fills its container from (the journey's + the second half): host memory, not a game static */
pc_store* pc_bigbag_scratch(void);
void pc_bigbag_log(const char* text);

/* ---- game (big_inventory.c) ---- */
/* the store's room kept for the second half, per category (container_caps.c lowers the capacity by it) */
int pc_bigbag_reserve(int category);
/* A save is being packaged. `sorted`/`order`: the bag put in order (vs_inventory_save's scratch copy:
 * vs_main_inventory_t, then vs_main_inventoryIndices_t). `journey`: the store the save would carry, or NULL
 * (the old slot's container is carried). Returns the store to fill the save's container from: `journey`
 * with the second half appended, or `journey` itself when it is NULL or has no room. */
pc_store* pc_bigbag_save_prepare(void* sorted, void* order, pc_store* journey);
/* the save file (port, file) is written and verified: the bag file is written against it */
void pc_bigbag_saved(int port, int file);
/* The storage a save carries: `journey` (the journey's store, or a copy the save made of it) with the second half
 * captured by pc_bigbag_capture appended (a host copy), or `journey` itself when nothing was captured or there
 * is no room (the bag file alone then). */
const pc_store* pc_bigbag_storage(const pc_store* journey);
/* The same for an autosave, which writes its bag file itself (pc_bigbag_auto_hold). */
const pc_store* pc_bigbag_auto_storage(const pc_store* journey);
/* a save was loaded (its first half is in the bag, its store is resident): the second half joins the bag */
void pc_bigbag_loaded(int port, int file);
/* the container menu loaded the store from the save file again: the second half leaves it (it is in the bag) */
void pc_bigbag_strip(int port, int file);

#ifdef __cplusplus
}
#endif
#endif
