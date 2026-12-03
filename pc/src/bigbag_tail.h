/* The bigger bag's second half <-> its saved form (bigbag.h): the conversions, as static functions for
 * big_inventory.c and pc/tests/big_inventory_probe.c. Needs the game's record types with VS_BIG_INVENTORY
 * (func_8006B57C_t.h). No libc: the game's is the PS1's. */
#pragma once

#include "pc/src/bigbag.h"

enum { _bbWeapon, _bbBlade, _bbGrip, _bbShield, _bbArmor, _bbGem }; /* the store's categories */

#define _BB_SHIELD_GEM 0x80 /* a gem set in a shield: its setItemIndex is the shield's slot | 0x80 */

static const int _bbCaps[PC_BIGBAG_CATEGORIES] = { VS_INVENTORY_WEAPONS, VS_INVENTORY_BLADES,
    VS_INVENTORY_GRIPS, VS_INVENTORY_SHIELDS, VS_INVENTORY_ARMOR, VS_INVENTORY_GEMS };

static void _bbZero(void* p, int n)
{
    char* b = p;
    while (n-- > 0)
        *b++ = 0;
}

static void _bbCopy(void* d, const void* s, int n)
{
    char* o = d;
    const char* i = s;
    while (n-- > 0)
        *o++ = *i++;
}

static int _bbSame(const void* a, const void* b, int n)
{
    const unsigned char* x = a;
    const unsigned char* y = b;
    while (n-- > 0)
        if (*x++ != *y++)
            return 0;
    return 1;
}

static int _bbSize(int c)
{
    switch (c) {
    case _bbWeapon: return sizeof(vs_main_inventoryWeapon);
    case _bbBlade: return sizeof(vs_main_inventoryBlade);
    case _bbGrip: return sizeof(vs_main_inventoryGrip);
    case _bbShield: return sizeof(vs_main_inventoryShield);
    case _bbArmor: return sizeof(vs_main_inventoryArmor);
    default: return sizeof(vs_main_inventoryGem);
    }
}

static void* _bbRec(vs_main_inventory_t* v, int c, int slot)
{
    switch (c) {
    case _bbWeapon: return &v->weapons[slot];
    case _bbBlade: return &v->blades[slot];
    case _bbGrip: return &v->grips[slot];
    case _bbShield: return &v->shields[slot];
    case _bbArmor: return &v->armor[slot];
    default: return &v->gems[slot];
    }
}

static int _bbOccupied(vs_main_inventory_t* v, int c, int slot)
{
    switch (c) {
    case _bbWeapon: return v->weapons[slot].blade != 0; /* a weapon is named by its blade */
    case _bbBlade: return v->blades[slot].id != 0;
    case _bbGrip: return v->grips[slot].id != 0;
    case _bbShield: return v->shields[slot].base.id != 0;
    case _bbArmor: return v->armor[slot].id != 0;
    default: return v->gems[slot].id != 0;
    }
}

static u_char* _bbOrder(vs_main_inventoryIndices_t* o, int c)
{
    switch (c) {
    case _bbWeapon: return o->weapons;
    case _bbBlade: return o->blades;
    case _bbGrip: return o->grips;
    case _bbShield: return o->shields;
    case _bbArmor: return o->armor;
    default: return o->gems;
    }
}

/* the category a reference `field` of an item of category `c` points into (as container_store.c) */
static int _bbRefTarget(int c, int field)
{
    return c == _bbWeapon ? (field == 0 ? _bbBlade : field == 1 ? _bbGrip : _bbGem) : _bbGem;
}

static int _bbRefCount(int c)
{
    return c == _bbWeapon ? 5 : c == _bbShield ? 3 : 0;
}

/* the category an item's parent is in (0: it has none) */
static int _bbParentTarget(const pc_store_item* it, int c)
{
    if (c == _bbBlade || c == _bbGrip)
        return _bbWeapon;
    if (c == _bbGem)
        return it->parent_shield ? _bbShield : _bbWeapon;
    return -1;
}

/* a 1-based bag slot link -> its 1-based position in the list (0: none, or not in the second half) */
static int _bbRank(const int* rank, int link, int cap)
{
    return link > 0 && link <= cap ? rank[link - 1] : 0;
}

/* The second half of a bag put in order (mod/inventory.h vs_inventory_save: its weapons and shields have
 * their parts in their own half) -> b, in the bag's display order (then any item the order lists miss). */
static void pc_bigbag_from_bag(pc_bigbag* b, vs_main_inventory_t* v, vs_main_inventoryIndices_t* o)
{
    static int rank[PC_BIGBAG_CATEGORIES][2 * PC_BIGBAG_MAX];
    int c, k, i, s;

    _bbZero(b, sizeof *b);
    for (c = 0; c < PC_BIGBAG_CATEGORIES; ++c) {
        int cap = _bbCaps[c];
        int half = cap / 2;
        u_char* list = _bbOrder(o, c);

        for (s = 0; s < cap; ++s)
            rank[c][s] = 0;
        for (i = 0; i < cap && list[i] != 0; ++i) {
            s = list[i] - 1;
            if (s >= half && s < cap && !rank[c][s] && _bbOccupied(v, c, s)) {
                b->slot[c][b->count[c]] = s;
                rank[c][s] = ++b->count[c];
            }
        }
        for (s = half; s < cap; ++s) {
            if (!rank[c][s] && _bbOccupied(v, c, s)) {
                b->slot[c][b->count[c]] = s;
                rank[c][s] = ++b->count[c];
            }
        }
    }
    for (c = 0; c < PC_BIGBAG_CATEGORIES; ++c) {
        for (k = 0; k < b->count[c]; ++k) {
            pc_store_item* it = &b->item[c][k];
            _bbCopy(it->rec, _bbRec(v, c, b->slot[c][k]), _bbSize(c));
            switch (c) {
            case _bbWeapon: {
                vs_main_inventoryWeapon* w = (vs_main_inventoryWeapon*)it->rec;
                it->ref[0] = _bbRank(rank[_bbBlade], w->blade, VS_INVENTORY_BLADES);
                it->ref[1] = _bbRank(rank[_bbGrip], w->grip, VS_INVENTORY_GRIPS);
                for (i = 0; i < 3; ++i) /* gems[3] is the QoL weapon slots' byte, kept */
                    it->ref[2 + i] = _bbRank(rank[_bbGem], w->gems[i], VS_INVENTORY_GEMS);
                w->index = 0, w->blade = 0, w->grip = 0, w->isEquipped = 0;
                w->gems[0] = w->gems[1] = w->gems[2] = 0;
                break;
            }
            case _bbShield: {
                vs_main_inventoryShield* sh = (vs_main_inventoryShield*)it->rec;
                for (i = 0; i < 3; ++i)
                    it->ref[i] = _bbRank(rank[_bbGem], sh->gems[i], VS_INVENTORY_GEMS);
                sh->index = 0, sh->isEquipped = 0;
                sh->gems[0] = sh->gems[1] = sh->gems[2] = 0;
                break;
            }
            case _bbBlade: {
                vs_main_inventoryBlade* r = (vs_main_inventoryBlade*)it->rec;
                it->parent = _bbRank(rank[_bbWeapon], (u_char)r->assembledWeaponIndex, VS_INVENTORY_WEAPONS);
                r->index = 0, r->assembledWeaponIndex = 0;
                break;
            }
            case _bbGrip: {
                vs_main_inventoryGrip* r = (vs_main_inventoryGrip*)it->rec;
                it->parent = _bbRank(rank[_bbWeapon], r->assembledWeaponIndex, VS_INVENTORY_WEAPONS);
                r->index = 0, r->assembledWeaponIndex = 0;
                break;
            }
            case _bbArmor:
                ((vs_main_inventoryArmor*)it->rec)->index = 0;
                break;
            default: {
                vs_main_inventoryGem* g = (vs_main_inventoryGem*)it->rec;
                if (g->setItemIndex & _BB_SHIELD_GEM) {
                    it->parent_shield = 1;
                    it->parent = _bbRank(rank[_bbShield], g->setItemIndex & ~_BB_SHIELD_GEM, VS_INVENTORY_SHIELDS);
                } else {
                    it->parent = _bbRank(rank[_bbWeapon], g->setItemIndex, VS_INVENTORY_WEAPONS);
                }
                if (!it->parent)
                    it->parent_shield = 0;
                g->index = 0, g->setItemIndex = 0;
                break;
            }
            }
        }
    }
}

/* a reference within b -> the 1-based bag slot its item went to (0: none, or it was not placed) */
static int _bbSlotOf(const int* placed, int count, int ref)
{
    return ref > 0 && ref <= count && placed[ref - 1] >= 0 ? placed[ref - 1] + 1 : 0;
}

/* b's items into the bag, each in the slot it came from, listed after the bag's items. A slot that is not
 * in the second half or is taken leaves its item out (a damaged file); returns how many were left out. */
static int pc_bigbag_to_bag(const pc_bigbag* b, vs_main_inventory_t* v, vs_main_inventoryIndices_t* o)
{
    static int placed[PC_BIGBAG_CATEGORIES][PC_BIGBAG_MAX];
    static u_char taken[PC_BIGBAG_CATEGORIES][2 * PC_BIGBAG_MAX];
    int c, k, i, n, left = 0;

    for (c = 0; c < PC_BIGBAG_CATEGORIES; ++c) {
        for (i = 0; i < _bbCaps[c]; ++i)
            taken[c][i] = 0;
        for (k = 0; k < b->count[c]; ++k) {
            int s = b->slot[c][k];
            if (s < _bbCaps[c] / 2 || s >= _bbCaps[c] || taken[c][s] || _bbOccupied(v, c, s)) {
                placed[c][k] = -1;
                ++left;
                continue;
            }
            taken[c][s] = 1;
            placed[c][k] = s;
        }
    }
    for (c = 0; c < PC_BIGBAG_CATEGORIES; ++c) {
        u_char* list = _bbOrder(o, c);
        for (n = 0; n < _bbCaps[c] && list[n] != 0; ++n) {
        }
        for (k = 0; k < b->count[c]; ++k) {
            const pc_store_item* it = &b->item[c][k];
            int s = placed[c][k];
            void* r;
            if (s < 0)
                continue;
            r = _bbRec(v, c, s);
            _bbCopy(r, it->rec, _bbSize(c));
            switch (c) {
            case _bbWeapon: {
                vs_main_inventoryWeapon* w = r;
                w->index = (char)(s + 1);
                w->isEquipped = 0;
                w->blade = (u_char)_bbSlotOf(placed[_bbBlade], b->count[_bbBlade], it->ref[0]);
                w->grip = (u_char)_bbSlotOf(placed[_bbGrip], b->count[_bbGrip], it->ref[1]);
                for (i = 0; i < 3; ++i)
                    w->gems[i] = (u_char)_bbSlotOf(placed[_bbGem], b->count[_bbGem], it->ref[2 + i]);
                break;
            }
            case _bbShield: {
                vs_main_inventoryShield* sh = r;
                sh->index = (char)(s + 1);
                sh->isEquipped = 0;
                for (i = 0; i < 3; ++i)
                    sh->gems[i] = (u_char)_bbSlotOf(placed[_bbGem], b->count[_bbGem], it->ref[i]);
                break;
            }
            case _bbBlade:
                ((vs_main_inventoryBlade*)r)->index = (char)(s + 1);
                ((vs_main_inventoryBlade*)r)->assembledWeaponIndex =
                    (char)_bbSlotOf(placed[_bbWeapon], b->count[_bbWeapon], it->parent);
                break;
            case _bbGrip:
                ((vs_main_inventoryGrip*)r)->index = (u_short)(s + 1);
                ((vs_main_inventoryGrip*)r)->assembledWeaponIndex =
                    (u_short)_bbSlotOf(placed[_bbWeapon], b->count[_bbWeapon], it->parent);
                break;
            case _bbArmor:
                ((vs_main_inventoryArmor*)r)->index = (u_char)(s + 1);
                ((vs_main_inventoryArmor*)r)->limb = 0;
                break;
            default: {
                vs_main_inventoryGem* g = r;
                int owner = it->parent_shield
                    ? _bbSlotOf(placed[_bbShield], b->count[_bbShield], it->parent)
                    : _bbSlotOf(placed[_bbWeapon], b->count[_bbWeapon], it->parent);
                g->index = (short)(s + 1);
                g->setItemIndex = (u_short)(owner && it->parent_shield ? owner | _BB_SHIELD_GEM : owner);
                break;
            }
            }
            if (n < _bbCaps[c])
                list[n++] = (u_char)(s + 1);
        }
    }
    return left;
}

/* ---- b and a store ---- */

/* an item of b as it sits in a store whose first item of each category from b is at base[] */
static pc_store_item _bbInStore(const pc_bigbag* b, int c, int k, const int* base)
{
    pc_store_item it = b->item[c][k];
    int f;
    for (f = 0; f < _bbRefCount(c); ++f)
        if (it.ref[f])
            it.ref[f] += base[_bbRefTarget(c, f)];
    if (it.parent && _bbParentTarget(&it, c) >= 0)
        it.parent += base[_bbParentTarget(&it, c)];
    return it;
}

/* b appended to a store (after its own items); 0 when a category has no room (nothing is added) */
static int pc_bigbag_append(pc_store* s, const pc_bigbag* b)
{
    int base[PC_BIGBAG_CATEGORIES];
    int c, k;

    for (c = 0; c < PC_BIGBAG_CATEGORIES; ++c) {
        base[c] = pc_store_count(s, c);
        if (base[c] + b->count[c] > PC_CTR_CAP_MAX)
            return 0;
    }
    for (c = 0; c < PC_BIGBAG_CATEGORIES; ++c) {
        for (k = 0; k < b->count[c]; ++k) {
            pc_store_item it = _bbInStore(b, c, k, base);
            pc_store_push(s, c, &it);
        }
    }
    return 1;
}

static int _bbSameItem(const pc_store_item* a, const pc_store_item* b)
{
    int f;
    if (!_bbSame(a->rec, b->rec, PC_STORE_REC) || a->parent != b->parent || a->parent_shield != b->parent_shield)
        return 0;
    for (f = 0; f < 5; ++f)
        if (a->ref[f] != b->ref[f])
            return 0;
    return 1;
}

/* the store's last items are b's, as pc_bigbag_append left them */
static int pc_bigbag_matches(const pc_store* s, const pc_bigbag* b)
{
    int base[PC_BIGBAG_CATEGORIES];
    int c, k;

    for (c = 0; c < PC_BIGBAG_CATEGORIES; ++c) {
        base[c] = pc_store_count(s, c) - b->count[c];
        if (base[c] < 0)
            return 0;
    }
    for (c = 0; c < PC_BIGBAG_CATEGORIES; ++c) {
        for (k = 0; k < b->count[c]; ++k) {
            pc_store_item it = _bbInStore(b, c, k, base);
            if (!_bbSameItem(pc_store_at(s, c, base[c] + k), &it))
                return 0;
        }
    }
    return 1;
}

/* the store's last b->count[] items of each category leave it (they refer only to each other) */
static void pc_bigbag_remove_tail(pc_store* s, const pc_bigbag* b)
{
    int c, k;
    for (c = 0; c < PC_BIGBAG_CATEGORIES; ++c)
        for (k = 0; k < b->count[c] && pc_store_count(s, c) > 0; ++k)
            pc_store_remove(s, c, pc_store_count(s, c) - 1);
}

/* Before b is restored from its file into the bag: whatever part of it the store still holds at its end
 * (the same records, in order, from b's first) leaves the store, so nothing is doubled. Items that are
 * not removed this way stay stored. */
static void pc_bigbag_drop_copies(pc_store* s, const pc_bigbag* b)
{
    int c, m, k;
    for (c = 0; c < PC_BIGBAG_CATEGORIES; ++c) {
        int have = pc_store_count(s, c);
        for (m = b->count[c] < have ? b->count[c] : have; m > 0; --m) {
            for (k = 0; k < m; ++k)
                if (!_bbSame(pc_store_at(s, c, have - m + k)->rec, b->item[c][k].rec, PC_STORE_REC))
                    break;
            if (k == m)
                break;
        }
        for (k = 0; k < m; ++k)
            pc_store_remove(s, c, pc_store_count(s, c) - 1);
    }
}
