/* The bag <-> store move (container_move.h). */
#ifdef PC_CONTAINER_OPS_PROBE
#include <sys/types.h>
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/func_8006B57C_t.h"
#else
#include "common.h"
#include "../../../pc/src/game/SLUS_010.40/main.h"
#endif
#include "container_move.h"

enum { WEAPON, BLADE, GRIP, SHIELD, ARMOR, GEM, MISC };

static const int bag_caps[7] = { VS_INVENTORY_WEAPONS, VS_INVENTORY_BLADES, VS_INVENTORY_GRIPS,
    VS_INVENTORY_SHIELDS, VS_INVENTORY_ARMOR, VS_INVENTORY_GEMS, VS_INVENTORY_MISC }; /* {8, 16, 16, 8, 16, 48, 64} */
static const size_t rec_size[7] = { sizeof(vs_main_inventoryWeapon), sizeof(vs_main_inventoryBlade),
    sizeof(vs_main_inventoryGrip), sizeof(vs_main_inventoryShield), sizeof(vs_main_inventoryArmor),
    sizeof(vs_main_inventoryGem), sizeof(vs_main_inventoryMisc) };

static void mzero(void* p, size_t n)
{
    unsigned char* b = p;
    while (n--)
        *b++ = 0;
}

static void mcopy(void* d, const void* s, size_t n)
{
    unsigned char* o = d;
    const unsigned char* i = s;
    while (n--)
        *o++ = *i++;
}

/* ---- the bag's records ---- */

static void* bag_rec(const pc_bag* b, int c, int slot)
{
    vs_main_inventory_t* v = b->items;
    switch (c) {
    case WEAPON: return &v->weapons[slot];
    case BLADE: return &v->blades[slot];
    case GRIP: return &v->grips[slot];
    case SHIELD: return &v->shields[slot];
    case ARMOR: return &v->armor[slot];
    case GEM: return &v->gems[slot];
    default: return &v->misc[slot];
    }
}

static int bag_id(const pc_bag* b, int c, int slot) /* 0: an empty record (a weapon is named by its blade) */
{
    vs_main_inventory_t* v = b->items;
    switch (c) {
    case WEAPON: return v->weapons[slot].blade;
    case BLADE: return v->blades[slot].id;
    case GRIP: return v->grips[slot].id;
    case SHIELD: return v->shields[slot].base.id;
    case ARMOR: return v->armor[slot].id;
    case GEM: return v->gems[slot].id;
    default: return v->misc[slot].id;
    }
}

static u_char* bag_order(const pc_bag* b, int c)
{
    vs_main_inventoryIndices_t* o = b->order;
    switch (c) {
    case WEAPON: return o->weapons;
    case BLADE: return o->blades;
    case GRIP: return o->grips;
    case SHIELD: return o->shields;
    case ARMOR: return o->armor;
    case GEM: return o->gems;
    default: return o->misc;
    }
}

static int bag_free(const pc_bag* b, int c) /* empty records */
{
    int i, n = 0;
    for (i = 0; i < bag_caps[c]; ++i)
        n += bag_id(b, c, i) == 0;
    return n;
}

static int bag_empty_slot(const pc_bag* b, int c)
{
    int i;
    for (i = 0; i < bag_caps[c]; ++i)
        if (bag_id(b, c, i) == 0)
            return i;
    return -1;
}

static void order_add(const pc_bag* b, int c, int slot)
{
    u_char* o = bag_order(b, c);
    int i;
    for (i = 0; i < bag_caps[c]; ++i) {
        if (o[i] == slot + 1)
            return;
        if (o[i] == 0) {
            o[i] = (u_char)(slot + 1);
            return;
        }
    }
}

static void order_remove(const pc_bag* b, int c, int slot)
{
    u_char* o = bag_order(b, c);
    int i, j;
    for (i = 0; i < bag_caps[c]; ++i) {
        if (o[i] == slot + 1) {
            for (j = i; j + 1 < bag_caps[c]; ++j)
                o[j] = o[j + 1];
            o[bag_caps[c] - 1] = 0;
            return;
        }
    }
}

/* a record emptied the way the game leaves it: zeroed but for its own index (container_ops.c pc_ctr_init_object) */
static void bag_clear(const pc_bag* b, int c, int slot)
{
    void* r = bag_rec(b, c, slot);
    mzero(r, rec_size[c]);
    switch (c) {
    case WEAPON: ((vs_main_inventoryWeapon*)r)->index = (char)(slot + 1); break;
    case BLADE: ((vs_main_inventoryBlade*)r)->index = (char)(slot + 1); break;
    case GRIP: ((vs_main_inventoryGrip*)r)->index = (u_short)(slot + 1); break;
    case SHIELD: ((vs_main_inventoryShield*)r)->index = (char)(slot + 1); break;
    case ARMOR: ((vs_main_inventoryArmor*)r)->index = (u_char)(slot + 1); break;
    case GEM: ((vs_main_inventoryGem*)r)->index = (short)(slot + 1); break;
    default: ((vs_main_inventoryMisc*)r)->index = (char)(slot + 1); break;
    }
    order_remove(b, c, slot);
}

/* a record's own index field, as the game writes it when an item is placed */
static void set_index(void* r, int c, int slot)
{
    switch (c) {
    case WEAPON: ((vs_main_inventoryWeapon*)r)->index = (char)(slot + 1); break;
    case BLADE: ((vs_main_inventoryBlade*)r)->index = (char)(slot + 1); break;
    case GRIP: ((vs_main_inventoryGrip*)r)->index = (u_short)(slot + 1); break;
    case SHIELD: ((vs_main_inventoryShield*)r)->index = (char)(slot + 1); break;
    case ARMOR: ((vs_main_inventoryArmor*)r)->index = (u_char)(slot + 1); break;
    case GEM: ((vs_main_inventoryGem*)r)->index = (short)(slot + 1); break;
    default: ((vs_main_inventoryMisc*)r)->index = (char)(slot + 1); break;
    }
}

/* ---- what an item is made of ---- */

enum { MAX_PARTS = 5 }; /* blade, grip, 3 gems */

/* a bag item's parts: the slots (0-based) of its blade, grip and gems; the count of each category's parts in
 * need[]. Weapon: blade, grip, up to 3 gems; shield: up to 3 gems. */
typedef struct {
    int blade, grip;     /* -1 none */
    int gem[3], gems;    /* the gems' slots */
} bag_parts;

static bag_parts bag_parts_of(const pc_bag* b, int c, int slot)
{
    bag_parts p;
    int i;
    mzero(&p, sizeof p);
    p.blade = p.grip = -1;
    if (c == WEAPON) {
        const vs_main_inventoryWeapon* w = &b->items->weapons[slot];
        if (w->blade && w->blade <= bag_caps[BLADE])
            p.blade = w->blade - 1;
        if (w->grip && w->grip <= bag_caps[GRIP])
            p.grip = w->grip - 1;
        for (i = 0; i < 3; ++i) /* gems[3] is the QoL weapon slots' byte, never a gem */
            if (w->gems[i] && w->gems[i] <= bag_caps[GEM])
                p.gem[p.gems++] = w->gems[i] - 1;
    } else if (c == SHIELD) {
        const vs_main_inventoryShield* s = &b->items->shields[slot];
        for (i = 0; i < 3; ++i)
            if (s->gems[i] && s->gems[i] <= bag_caps[GEM])
                p.gem[p.gems++] = s->gems[i] - 1;
    }
    return p;
}

static int store_room(const pc_store* s, int c, int more)
{
    return pc_store_count(s, c) + more <= pc_ctr_cap(c);
}

/* the stacks of a misc item in the store that have room: how many of `count` they take (to PC_CTR_STACK each) */
static int store_pour(const pc_store* s, int id, int count)
{
    int i, taken = 0;
    for (i = 0; i < s->count[MISC] && taken < count; ++i) {
        const vs_main_inventoryMisc* m = (const vs_main_inventoryMisc*)s->item[MISC][i].rec;
        int room = PC_CTR_STACK - m->count;
        if (m->id == id && room > 0)
            taken += room < count - taken ? room : count - taken;
    }
    return taken;
}

static int bag_pour(const pc_bag* b, int id, int count)
{
    int i, taken = 0;
    for (i = 0; i < bag_caps[MISC] && taken < count; ++i) {
        const vs_main_inventoryMisc* m = &b->items->misc[i];
        int room = PC_CTR_STACK - m->count;
        if (m->id == id && room > 0)
            taken += room < count - taken ? room : count - taken;
    }
    return taken;
}

/* how many of a stack: the whole stack, or `count` of it */
static int take_count(int have, int count)
{
    return count > 0 && count < have ? count : have;
}

/* ---- bag to store ---- */

int pc_move_can_store(const pc_store* s, const pc_bag* bag, int c, int slot, int count)
{
    bag_parts p;
    vs_main_inventory_t* v = bag->items;

    if (c < 0 || c > MISC || slot < 0 || slot >= bag_caps[c] || bag_id(bag, c, slot) == 0)
        return PC_MOVE_NO_ITEM;
    switch (c) {
    case WEAPON:
        if (v->weapons[slot].isEquipped)
            return PC_MOVE_EQUIPPED;
        break;
    case SHIELD:
        if (v->shields[slot].isEquipped)
            return PC_MOVE_EQUIPPED;
        break;
    case ARMOR:
        if (v->armor[slot].limb)
            return PC_MOVE_EQUIPPED;
        break;
    case BLADE:
        if (v->blades[slot].assembledWeaponIndex)
            return PC_MOVE_ASSEMBLED;
        break;
    case GRIP:
        if (v->grips[slot].assembledWeaponIndex)
            return PC_MOVE_ASSEMBLED;
        break;
    case GEM:
        if (v->gems[slot].setItemIndex)
            return PC_MOVE_ASSEMBLED;
        break;
    case MISC: {
        int take = take_count(v->misc[slot].count, count);
        int rest;
        if (v->misc[slot].id >= PC_CTR_FIRST_KEY)
            return PC_MOVE_KEY;
        rest = take - store_pour(s, v->misc[slot].id, take);
        return rest > 0 && !store_room(s, MISC, 1) ? PC_MOVE_FULL : PC_MOVE_OK;
    }
    }
    p = bag_parts_of(bag, c, slot);
    if (!store_room(s, c, 1))
        return PC_MOVE_FULL;
    if (c == WEAPON && ((p.blade >= 0 && !store_room(s, BLADE, 1)) || (p.grip >= 0 && !store_room(s, GRIP, 1))))
        return PC_MOVE_FULL;
    if (p.gems && !store_room(s, GEM, p.gems))
        return PC_MOVE_FULL;
    return PC_MOVE_OK;
}

/* the bag's record as a store item: its record bytes with every reference and its own index cleared (the store's
 * references are wide and its own; the conversion writes the game's narrow ones) */
static pc_store_item item_from_bag(const pc_bag* b, int c, int slot)
{
    pc_store_item it;
    mzero(&it, sizeof it);
    mcopy(it.rec, bag_rec(b, c, slot), rec_size[c]);
    switch (c) {
    case WEAPON: {
        vs_main_inventoryWeapon* w = (vs_main_inventoryWeapon*)it.rec;
        w->index = 0, w->blade = 0, w->grip = 0, w->isEquipped = 0, w->gems[0] = w->gems[1] = w->gems[2] = 0;
        break;
    }
    case BLADE: ((vs_main_inventoryBlade*)it.rec)->index = 0, ((vs_main_inventoryBlade*)it.rec)->assembledWeaponIndex = 0; break;
    case GRIP: ((vs_main_inventoryGrip*)it.rec)->index = 0, ((vs_main_inventoryGrip*)it.rec)->assembledWeaponIndex = 0; break;
    case SHIELD: {
        vs_main_inventoryShield* sh = (vs_main_inventoryShield*)it.rec;
        sh->index = 0, sh->isEquipped = 0, sh->gems[0] = sh->gems[1] = sh->gems[2] = 0;
        break;
    }
    case ARMOR: ((vs_main_inventoryArmor*)it.rec)->index = 0; break;
    case GEM: ((vs_main_inventoryGem*)it.rec)->index = 0, ((vs_main_inventoryGem*)it.rec)->setItemIndex = 0; break;
    default: ((vs_main_inventoryMisc*)it.rec)->index = 0; break;
    }
    return it;
}

int pc_move_to_store(pc_store* s, pc_bag* bag, int c, int slot, int count, int* moved)
{
    int r = pc_move_can_store(s, bag, c, slot, count);
    int i, n;
    bag_parts p;

    if (moved)
        *moved = 0;
    if (r != PC_MOVE_OK)
        return r;
    if (c == MISC) {
        vs_main_inventoryMisc* m = &bag->items->misc[slot];
        int take = take_count(m->count, count), left = take;
        for (i = 0; i < s->count[MISC] && left > 0; ++i) {
            vs_main_inventoryMisc* t = (vs_main_inventoryMisc*)s->item[MISC][i].rec;
            int room = PC_CTR_STACK - t->count;
            if (t->id == m->id && room > 0) {
                int put = room < left ? room : left;
                t->count = (char)(t->count + put);
                left -= put;
            }
        }
        if (left > 0) {
            pc_store_item it = item_from_bag(bag, MISC, slot);
            ((vs_main_inventoryMisc*)it.rec)->count = (char)left;
            pc_store_push(s, MISC, &it);
        }
        if (take == m->count)
            bag_clear(bag, MISC, slot);
        else
            m->count = (char)(m->count - take);
        if (moved)
            *moved = take;
        return PC_MOVE_OK;
    }
    p = bag_parts_of(bag, c, slot);
    {
        pc_store_item top = item_from_bag(bag, c, slot);
        int pos_top = pc_store_count(s, c) + 1;

        if (c == WEAPON) {
            if (p.blade >= 0) {
                pc_store_item it = item_from_bag(bag, BLADE, p.blade);
                it.parent = pos_top;
                top.ref[0] = pc_store_push(s, BLADE, &it);
            }
            if (p.grip >= 0) {
                pc_store_item it = item_from_bag(bag, GRIP, p.grip);
                it.parent = pos_top;
                top.ref[1] = pc_store_push(s, GRIP, &it);
            }
        }
        for (n = 0; n < p.gems; ++n) {
            pc_store_item it = item_from_bag(bag, GEM, p.gem[n]);
            it.parent = pos_top;
            it.parent_shield = c == SHIELD;
            top.ref[c == WEAPON ? 2 + n : n] = pc_store_push(s, GEM, &it);
        }
        pc_store_push(s, c, &top);
    }
    /* the bag lets go of all of it */
    if (c == WEAPON) {
        if (p.blade >= 0)
            bag_clear(bag, BLADE, p.blade);
        if (p.grip >= 0)
            bag_clear(bag, GRIP, p.grip);
    }
    for (n = 0; n < p.gems; ++n)
        bag_clear(bag, GEM, p.gem[n]);
    bag_clear(bag, c, slot);
    if (moved)
        *moved = 1;
    return PC_MOVE_OK;
}

/* ---- store to bag ---- */

/* a store item's parts as store indices (0-based, -1 none) */
typedef struct {
    int blade, grip, gem[3], gems;
} store_parts;

static store_parts store_parts_of(const pc_store* s, int c, int index)
{
    store_parts p;
    const pc_store_item* it = &s->item[c][index];
    int f;
    mzero(&p, sizeof p);
    p.blade = p.grip = -1;
    if (c == WEAPON) {
        p.blade = it->ref[0] ? it->ref[0] - 1 : -1;
        p.grip = it->ref[1] ? it->ref[1] - 1 : -1;
    }
    if (c == WEAPON || c == SHIELD)
        for (f = c == WEAPON ? 2 : 0; f < (c == WEAPON ? 5 : 3); ++f)
            if (it->ref[f])
                p.gem[p.gems++] = it->ref[f] - 1;
    return p;
}

int pc_move_can_fetch(const pc_store* s, const pc_bag* bag, int c, int index, int count)
{
    const pc_store_item* it;
    store_parts p;

    if (c < 0 || c > MISC || index < 0 || index >= pc_store_count(s, c))
        return PC_MOVE_NO_ITEM;
    it = &s->item[c][index];
    if ((c == BLADE || c == GRIP || c == GEM) && it->parent)
        return PC_MOVE_ASSEMBLED;
    if (c == MISC) {
        const vs_main_inventoryMisc* m = (const vs_main_inventoryMisc*)it->rec;
        int take = take_count(m->count, count);
        int rest = take - bag_pour(bag, m->id, take);
        return rest > 0 && bag_free(bag, MISC) < 1 ? PC_MOVE_FULL : PC_MOVE_OK;
    }
    p = store_parts_of(s, c, index);
    if (bag_free(bag, c) < 1)
        return PC_MOVE_FULL;
    if (c == WEAPON && ((p.blade >= 0 && bag_free(bag, BLADE) < 1) || (p.grip >= 0 && bag_free(bag, GRIP) < 1)))
        return PC_MOVE_FULL;
    if (p.gems && bag_free(bag, GEM) < p.gems)
        return PC_MOVE_FULL;
    return PC_MOVE_OK;
}

/* a store item placed in the bag's first empty record of its category (narrow references are the caller's) */
static int place(const pc_bag* b, int c, const pc_store_item* it)
{
    int slot = bag_empty_slot(b, c);
    void* r;
    if (slot < 0)
        return -1;
    r = bag_rec(b, c, slot);
    mcopy(r, it->rec, rec_size[c]);
    set_index(r, c, slot);
    order_add(b, c, slot);
    return slot;
}

int pc_move_to_bag(pc_store* s, pc_bag* bag, int c, int index, int count, int* moved)
{
    int r = pc_move_can_fetch(s, bag, c, index, count);
    int i, n;
    store_parts p;
    pc_store_item top;

    if (moved)
        *moved = 0;
    if (r != PC_MOVE_OK)
        return r;
    if (c == MISC) {
        vs_main_inventoryMisc* m = (vs_main_inventoryMisc*)s->item[MISC][index].rec;
        int take = take_count(m->count, count), left = take;
        for (i = 0; i < bag_caps[MISC] && left > 0; ++i) {
            vs_main_inventoryMisc* t = &bag->items->misc[i];
            int room = PC_CTR_STACK - t->count;
            if (t->id == m->id && room > 0) {
                int put = room < left ? room : left;
                t->count = (char)(t->count + put);
                left -= put;
            }
        }
        if (left > 0) {
            pc_store_item it = s->item[MISC][index];
            ((vs_main_inventoryMisc*)it.rec)->count = (char)left;
            place(bag, MISC, &it);
        }
        if (take == m->count)
            pc_store_remove(s, MISC, index);
        else
            m->count = (char)(m->count - take);
        if (moved)
            *moved = take;
        return PC_MOVE_OK;
    }
    p = store_parts_of(s, c, index);
    top = s->item[c][index];
    {
        int slot_top;
        int slot_blade = -1, slot_grip = -1, slot_gem[3] = { -1, -1, -1 };
        vs_main_inventoryWeapon* w;
        vs_main_inventoryShield* sh;

        /* the parts are placed first: the top item's references are their slots */
        if (c == WEAPON) {
            if (p.blade >= 0)
                slot_blade = place(bag, BLADE, &s->item[BLADE][p.blade]);
            if (p.grip >= 0)
                slot_grip = place(bag, GRIP, &s->item[GRIP][p.grip]);
        }
        for (n = 0; n < p.gems; ++n)
            slot_gem[n] = place(bag, GEM, &s->item[GEM][p.gem[n]]);
        /* the top item: the references are the bag's slots + 1 */
        w = (vs_main_inventoryWeapon*)top.rec;
        sh = (vs_main_inventoryShield*)top.rec;
        if (c == WEAPON) {
            w->blade = (u_char)(slot_blade + 1);
            w->grip = (u_char)(slot_grip + 1);
            w->isEquipped = 0;
            for (n = 0; n < 3; ++n)
                w->gems[n] = (u_char)(n < p.gems ? slot_gem[n] + 1 : 0);
        } else if (c == SHIELD) {
            sh->isEquipped = 0;
            for (n = 0; n < 3; ++n)
                sh->gems[n] = (u_char)(n < p.gems ? slot_gem[n] + 1 : 0);
        }
        if (c == ARMOR)
            ((vs_main_inventoryArmor*)top.rec)->limb = 0;
        slot_top = place(bag, c, &top);
        /* the parts name their parent */
        if (c == WEAPON) {
            if (slot_blade >= 0)
                bag->items->blades[slot_blade].assembledWeaponIndex = (char)(slot_top + 1);
            if (slot_grip >= 0)
                bag->items->grips[slot_grip].assembledWeaponIndex = (u_short)(slot_top + 1);
        }
        for (n = 0; n < p.gems; ++n)
            bag->items->gems[slot_gem[n]].setItemIndex = (u_short)(c == SHIELD ? ((slot_top + 1) | gemTargetShield) : slot_top + 1);
    }
    /* the store lets go of it: the top item, then its parts, the highest index first within a category */
    {
        int a, b, t;
        int gem_idx[3];
        for (n = 0; n < p.gems; ++n)
            gem_idx[n] = p.gem[n];
        for (a = 0; a < p.gems; ++a) /* descending */
            for (b = a + 1; b < p.gems; ++b)
                if (gem_idx[b] > gem_idx[a])
                    t = gem_idx[a], gem_idx[a] = gem_idx[b], gem_idx[b] = t;
        pc_store_remove(s, c, index);
        if (c == WEAPON) {
            if (p.blade >= 0)
                pc_store_remove(s, BLADE, p.blade);
            if (p.grip >= 0)
                pc_store_remove(s, GRIP, p.grip);
        }
        for (n = 0; n < p.gems; ++n)
            pc_store_remove(s, GEM, gem_idx[n]);
    }
    if (moved)
        *moved = 1;
    return PC_MOVE_OK;
}
