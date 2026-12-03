/* The core's named effects (menu_effects.h). */
#include "common.h"
#include "../../../pc/src/game/SLUS_010.40/main.h"
#include "container_move.h"
#include "container_resident.h"
#include "loot_storage.h"
#include "menu_effects.h"

static pc_bag bag(void)
{
    pc_bag b;
    b.items = &vs_main_inventory;
    b.order = &vs_main_inventoryIndices;
    return b;
}

static const void* loot_inventory;
static int done;
static unsigned char loot_stored[PC_STORE_CATEGORIES][256 / 8];

static int same(const char* a, const char* b)
{
    while (*a && *a == *b)
        ++a, ++b;
    return *a == *b;
}

void pc_effect_loot_session(const void* inventory) { loot_inventory = inventory; }

void pc_effect_reset(void)
{
    int c, k;

    done = 0;
    for (c = 0; c < PC_STORE_CATEGORIES; ++c)
        for (k = 0; k < 256 / 8; ++k)
            loot_stored[c][k] = 0;
}

int pc_effect_done(void) { return done; }

int pc_effect_loot_stored(int category, int record)
{
    if (category < 0 || category >= PC_STORE_CATEGORIES || record < 0 || record > 255)
        return 0;
    return (loot_stored[category][record >> 3] >> (record & 7)) & 1;
}

static int store_bag(int category, int slot, int run)
{
    pc_store* s = pc_resident_get();
    pc_bag b = bag();
    int r;

    if (!s)
        return PC_MOVE_NO_STORE;
    if (!run)
        return pc_move_can_store(s, &b, category, slot, 0);
    r = pc_move_to_store(s, &b, category, slot, 0, NULL);
    if (r == PC_MOVE_OK)
        vs_main_settings.containerEmpty = 0; /* (the container menu skips an empty container's load) */
    return r;
}

static int store_loot(int category, int record, int run)
{
    int r;

    if (!loot_inventory)
        return PC_MOVE_NO_ITEM;
    if (!run)
        return pc_loot_can_store(loot_inventory, category, record);
    r = pc_loot_store(loot_inventory, category, record);
    if (r == PC_MOVE_OK && category >= 0 && category < PC_STORE_CATEGORIES && record >= 0 && record < 256)
        loot_stored[category][record >> 3] |= (unsigned char)(1 << (record & 7));
    return r;
}

static int effect(const char* name, int category, int index, int run)
{
    int r;

    if (same(name, "container.store_bag_item"))
        r = store_bag(category, index, run);
    else if (same(name, "container.store_loot_row"))
        r = store_loot(category, index, run);
    else
        return PC_EFFECT_UNKNOWN;
    if (run && r == PC_MOVE_OK)
        ++done;
    return r;
}

int pc_effect_check(const char* name, int category, int index) { return effect(name, category, index, 0); }
int pc_effect_run(const char* name, int category, int index) { return effect(name, category, index, 1); }
int pc_effect_store_bag_item(int category, int slot) { return store_bag(category, slot, 1); }

const char* pc_effect_code(int result)
{
    switch (result) {
    case PC_MOVE_OK: return "ok";
    case PC_MOVE_FULL: return "full";
    case PC_MOVE_NO_ITEM: return "no_item";
    case PC_MOVE_ASSEMBLED: return "assembled";
    case PC_MOVE_EQUIPPED: return "equipped";
    case PC_MOVE_NO_STORE: return "no_store";
    case PC_MOVE_KEY: return "key";
    default: return "refused";
    }
}
