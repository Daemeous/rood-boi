/* The move between the bag and the resident container: what "send to storage" (the bag's, and loot that does not
 * fit) and "take out" call. Both directions work on the bag (the game's vs_main_inventory and its display order,
 * vs_main_inventoryIndices) and the store (container_store.h), all or nothing: the checks run first, and a move that
 * is refused changes neither. When it succeeds the item has left one side and is whole on the other: a weapon with
 * its blade, grip and gems, a shield with its gems, a misc stack poured into the destination's stacks of the same
 * item (to PC_CTR_STACK each) with the rest in a new one.
 *
 * Not movable: key items and sigils (the misc ids from PC_CTR_FIRST_KEY: flags of the journey, PC_MOVE_KEY; the loot's keys
 * are flags and never reach the bag), the equipped weapon, shield or armor, and a blade, grip or gem that is part of a
 * weapon or shield (move that one). The destination's room is the bag's
 * capacities ({8, 16, 16, 8, 16, 48, 64}) or the store's (pc_ctr_cap). No record limit applies in the store:
 * its references are wide. The bag's records keep their slots (the equipment names bag slots), only the display
 * order moves. Pure C like container_ops.h (the game's libc is the PS1's: no memcpy family). */
#ifndef ROOD_UI_CONTAINER_MOVE_H
#define ROOD_UI_CONTAINER_MOVE_H

#include "container_ops.h"
#include "container_store.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    vs_main_inventory_t* items;        /* vs_main_inventory */
    vs_main_inventoryIndices_t* order; /* vs_main_inventoryIndices: per category the slots + 1 in display order, 0 ends */
} pc_bag;

enum {
    PC_MOVE_OK = 0,
    PC_MOVE_FULL = 1,      /* the destination has no room: a category of the item or of its parts is at its capacity */
    PC_MOVE_NO_ITEM = 2,   /* nothing there (or a category that is not stored) */
    PC_MOVE_ASSEMBLED = 3, /* a blade, grip or gem that is part of a weapon or shield: move the weapon or shield */
    PC_MOVE_EQUIPPED = 4,  /* the equipped weapon, shield or armor */
    PC_MOVE_NO_STORE = 5,  /* the game holds no container for this journey (callers that find the store: container_resident.h) */
    PC_MOVE_KEY = 6        /* a key or sigil: a flag of the journey, never stored (the container menu refuses them too) */
};

/* The checks, changing nothing: PC_MOVE_OK or the reason. `category` 0..6 (the container's: weapon, blade, grip, shield,
 * armor, gem, misc), `slot` the bag record (0-based) or `index` the store item (0-based); `count` for a misc stack
 * how many (0 or more than it has: all of it). */
int pc_move_can_store(const pc_store* s, const pc_bag* bag, int category, int slot, int count);
int pc_move_can_fetch(const pc_store* s, const pc_bag* bag, int category, int index, int count);

/* Bag to store. *moved (may be NULL) is how many misc went (1 for any other item). */
int pc_move_to_store(pc_store* s, pc_bag* bag, int category, int slot, int count, int* moved);
/* Store to bag; the store's items after the removed ones move up (every index shifts, as pc_store_remove). */
int pc_move_to_bag(pc_store* s, pc_bag* bag, int category, int index, int count, int* moved);

#ifdef __cplusplus
}
#endif
#endif
