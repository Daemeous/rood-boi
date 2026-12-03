/* Loot to the journey's container (loot_storage.h): the loot_row effect's move. */
#include "common.h"
#include "../../../pc/src/game/SLUS_010.40/main.h"
#include "container_move.h"
#include "container_resident.h"
#include "loot_storage.h"

static vs_main_inventory_t scratch;        /* a copy of the loot's inventory: the move empties what it takes from */
static vs_main_inventoryIndices_t order;   /* (the loot has no display order: the move's lists are thrown away) */

static void copy_in(const void* loot_inventory)
{
    unsigned char* o = (unsigned char*)&scratch;
    const unsigned char* i = loot_inventory;
    unsigned n = sizeof scratch;

    while (n--)
        *o++ = *i++;
    o = (unsigned char*)&order;
    n = sizeof order;
    while (n--)
        *o++ = 0;
}

int pc_loot_can_store(const void* loot_inventory, int category, int index)
{
    pc_store* s = pc_resident_get();
    pc_bag bag;

    if (!s)
        return PC_MOVE_NO_STORE;
    copy_in(loot_inventory);
    bag.items = &scratch;
    bag.order = &order;
    return pc_move_can_store(s, &bag, category, index, 0);
}

int pc_loot_store(const void* loot_inventory, int category, int index)
{
    pc_store* s = pc_resident_get();
    pc_bag bag;
    int r;

    if (!s)
        return PC_MOVE_NO_STORE;
    copy_in(loot_inventory);
    bag.items = &scratch;
    bag.order = &order;
    r = pc_move_to_store(s, &bag, category, index, 0, NULL);
    if (r == PC_MOVE_OK)
        vs_main_settings.containerEmpty = 0; /* (the container menu skips an empty container's load) */
    return r;
}
