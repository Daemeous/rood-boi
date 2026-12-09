/* The resident storage container (pc/docs/plans/2026-11-28-resident-container.md).
 *
 * Host-native: not in the game's RAM image (a static of a game unit, so a save state carries it), not a game struct. Per category an
 * array of items in display order (the order the card's container section is
 * packed in), each the game's record bytes plus wide references (int, 1-based
 * positions in the other categories' arrays), so no record limit (a weapon's
 * blade and grip are u_char, its own index a char, in the game's records)
 * bounds it. The capacity (pc_ctr_cap, container_caps.h, up to 999) limits what is
 * added (the move API); what is loaded is never cut by it.
 *
 * Conversion to and from the game's working container (vs_menu_containerData, which is as wide as the store) is a
 * record-by-record renumbering; to a card section it keeps what the card's arrays and the records' narrow fields hold. Pure C: includes the game's record
 * types like container_ops.h (common.h, or <sys/types.h> in the probe, then
 * BATTLE.PRG/func_8006B57C_t.h). */
#ifndef ROOD_UI_CONTAINER_STORE_H
#define ROOD_UI_CONTAINER_STORE_H

#include <stddef.h>
#include "container_caps.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { PC_STORE_CATEGORIES = 7, PC_STORE_REC = 64, PC_STORE_GEMS = 3, PC_STORE_VERSION = 1 };

typedef struct {
    unsigned char rec[PC_STORE_REC]; /* the game's record, its narrow reference bytes and its own index cleared (container_store.c canon) */
    int ref[5];       /* weapon: blade, grip, gem x3; shield: gem x3; else 0 (1-based positions) */
    int parent;       /* blade, grip: the weapon; gem: the weapon or shield it is set in (1-based, 0 none) */
    int parent_shield; /* gem: parent is a shield */
} pc_store_item;

/* the size of a card's container section (vs_menu_cardContainer) */
enum { PC_STORE_CARD_BYTES = 0x3C00 };

typedef struct pc_store {
    pc_store_item item[PC_STORE_CATEGORIES][PC_CTR_CAP_MAX]; /* static room for 999 of each: no allocator (the game's libc is the PS1's) */
    int count[PC_STORE_CATEGORIES];
    int valid; /* a journey's container is held (loaded or begun) */
} pc_store;

/* the one the game holds during play */
pc_store* pc_store_resident(void);

void pc_store_reset(pc_store* s); /* empty and not valid */
void pc_store_copy(pc_store* to, const pc_store* from); /* the used items only (a store is 600 KB) */
void pc_store_clear(pc_store* s); /* empty (and valid) */
int pc_store_count(const pc_store* s, int category);
pc_store_item* pc_store_at(const pc_store* s, int category, int index); /* 0-based, NULL out of range */
/* appends; returns the new 1-based position, 0 past PC_CTR_CAP_MAX (the setting's capacity is the
 * callers' to check: container_move.h) */
int pc_store_push(pc_store* s, int category, const pc_store_item* item);
/* removes item `index` (0-based), later items move up and every reference (and parent) renumbers; the
 * references to the removed item become 0 */
void pc_store_remove(pc_store* s, int category, int index);

/* The working container (vs_menu_containerData, 999 slots of each category with wide references; the display order
 * in `indices`, or the slot order when NULL) -> the store: the occupied slots (pc_ctr_item_id: a weapon is in its slot
 * while it has a blade) in display order, references renumbered to positions; a reference to an empty slot is 0. */
int pc_store_from_work(pc_store* s, const void* data /* vs_menu_containerData */, const void* indices /* vs_menu_containerIndices or NULL */);
/* The store -> a working container packed in display order (record i in slot i; `indices` the identity, may be NULL).
 * Everything fits: the working container has the store's room. */
void pc_store_to_work(const pc_store* s, void* data, void* indices);

/* A card's container section (vs_menu_cardContainer, 0x3C00 bytes, the game's narrow references and the PS1 container's
 * limits) -> the store (what the old saves carry, imported unchanged). */
int pc_store_from_card(pc_store* s, const void* card);
/* The store -> a card section: as much as fits (the first records of each category), an item left out takes with it
 * what is part of it and what it is part of (a weapon its blade, grip and gems, a gem its weapon or shield), written
 * regardless. Returns how many items were left out (they are in the sidecar). */
int pc_store_to_card(const pc_store* s, void* card);

/* FNV-1a 64 of the card's container section (0x3C00 bytes) */
unsigned long long pc_store_digest(const void* legacy_data);

/* The native format (little endian, written field by field): "RCTR", u32 version, u64 digest, 7 x u32 counts, then the
 * items. serialize returns the bytes it needs (writes when `cap` allows, else nothing); deserialize returns 0, or
 * -1 bad magic/truncated, -2 an unknown version, -3 a count past PC_CTR_CAP_MAX or an invalid reference (the store is
 * left as it was). */
size_t pc_store_serialize(const pc_store* s, unsigned long long digest, unsigned char* out, size_t cap);
int pc_store_deserialize(pc_store* s, const unsigned char* in, size_t len, unsigned long long* digest);

/* A save's container (container_store_file.c, host side: it reads and writes files). `card` is the container section
 * of the card image (0x3C00 bytes). Loads the sidecar `path` when it is valid and was written against these card bytes
 * (returns 1), else imports the card's (returns 0). */
int pc_store_load_for_card(pc_store* s, const void* card, const char* sidecar_path);
/* the sidecar alone (atomically: a temp file renamed), written against the card section whose digest is `digest`;
 * returns 1 on success */
int pc_store_write_sidecar(const pc_store* s, unsigned long long digest, const char* sidecar_path);

#ifdef __cplusplus
}
#endif
#endif
