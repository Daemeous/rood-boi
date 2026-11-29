/* The resident storage container (container_store.h; pc/docs/plans/2026-11-28-resident-container.md). */
#ifdef PC_CONTAINER_OPS_PROBE
#include <sys/types.h>
#include "../../../pc/src/game/BATTLE/BATTLE.PRG/func_8006B57C_t.h"
#else
#include "common.h"
#include "../../../pc/src/game/SLUS_010.40/main.h"
#endif
#include "container_store.h"

/* (the game's libc is the PS1's: no memcpy family, no allocator, no stdio; the file side is container_store_file.c) */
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
static void mmove(void* d, const void* s, size_t n)
{
    unsigned char* o = d;
    const unsigned char* i = s;
    if (o < i)
        while (n--)
            *o++ = *i++;
    else
        for (o += n, i += n; n--;)
            *--o = *--i;
}
#define INT_MAX 0x7FFFFFFF

typedef char pc_store_unsigned_char[(char)-1 > 0 ? 1 : -1]; /* the game's char is unsigned (-funsigned-char) */

enum { WEAPON, BLADE, GRIP, SHIELD, ARMOR, GEM, MISC };

_Static_assert(sizeof(vs_menu_cardContainer) == PC_STORE_CARD_BYTES, "card container");
_Static_assert(sizeof(vs_menu_containerData) % 4 == 0 && sizeof(vs_menu_containerIndices) % 4 == 0 && sizeof(vs_menu_inventoryStorage_t) % 4 == 0,
    "the game zeroes and copies the working containers by words");
_Static_assert(VS_MENU_CONTAINER_SLOTS == PC_CTR_CAP_MAX, "the working container and the capacity agree");
_Static_assert(sizeof(vs_main_inventoryWeapon) <= PC_STORE_REC, "record");
_Static_assert(sizeof(vs_main_inventoryShield) <= PC_STORE_REC, "record");
_Static_assert(sizeof(vs_main_inventoryBlade) <= PC_STORE_REC, "record");
_Static_assert(sizeof(vs_main_inventoryGrip) <= PC_STORE_REC, "record");
_Static_assert(sizeof(vs_main_inventoryArmor) <= PC_STORE_REC, "record");
_Static_assert(sizeof(vs_main_inventoryGem) <= PC_STORE_REC, "record");
_Static_assert(sizeof(vs_main_inventoryMisc) <= PC_STORE_REC, "record");

static const size_t rec_sizes[7] = { sizeof(vs_main_inventoryWeapon), sizeof(vs_main_inventoryBlade),
    sizeof(vs_main_inventoryGrip), sizeof(vs_main_inventoryShield), sizeof(vs_main_inventoryArmor),
    sizeof(vs_main_inventoryGem), sizeof(vs_main_inventoryMisc) };

/* What a card's container section holds per category (the PS1 container's limits: the only place they survive) */
static const int card_slots[7] = { 32, 64, 64, 32, 64, 192, 256 };

/* The most items of a category the game's narrow records can refer to: a weapon is named by a char (a blade's or grip's
 * assembledWeaponIndex) and by a gem's u_short, a shield by 7 bits of one (gemTargetShield is 0x80), a blade, grip or
 * gem by a u_char (a weapon's or shield's slots). Armor and misc are referred to by nothing. */
static const int narrow_max[7] = { 127, 255, 255, 127, INT_MAX, 255, INT_MAX };

/* the record bytes of an item as the store keeps them: the game's reference bytes (narrow: they cannot name a position
 * past 255) and its own index (the slot it sat in) cleared, written again when the item goes to a container */
static void canon(void* rec, int c)
{
    switch (c) {
    case WEAPON: {
        vs_main_inventoryWeapon* w = rec;
        w->index = 0, w->blade = 0, w->grip = 0, w->gems[0] = w->gems[1] = w->gems[2] = 0; /* gems[3]: the QoL slots' byte */
        break;
    }
    case BLADE: ((vs_main_inventoryBlade*)rec)->index = 0, ((vs_main_inventoryBlade*)rec)->assembledWeaponIndex = 0; break;
    case GRIP: ((vs_main_inventoryGrip*)rec)->index = 0, ((vs_main_inventoryGrip*)rec)->assembledWeaponIndex = 0; break;
    case SHIELD: {
        vs_main_inventoryShield* s = rec;
        s->index = 0, s->gems[0] = s->gems[1] = s->gems[2] = 0;
        break;
    }
    case ARMOR: ((vs_main_inventoryArmor*)rec)->index = 0; break;
    case GEM: ((vs_main_inventoryGem*)rec)->index = 0, ((vs_main_inventoryGem*)rec)->setItemIndex = 0; break;
    default: ((vs_main_inventoryMisc*)rec)->index = 0; break;
    }
}

/* the card section's record of a category, a slot (0-based) */
static void* card_rec(vs_menu_cardContainer* d, int c, int slot)
{
    switch (c) {
    case WEAPON: return &d->weapons[slot];
    case BLADE: return &d->blades[slot];
    case GRIP: return &d->grips[slot];
    case SHIELD: return &d->shields[slot];
    case ARMOR: return &d->armor[slot];
    case GEM: return &d->gems[slot];
    default: return &d->misc[slot];
    }
}

/* the working container's record of a category, a slot (0-based) */
static void* work_rec(vs_menu_containerData* d, int c, int slot)
{
    switch (c) {
    case WEAPON: return &d->weapons[slot];
    case BLADE: return &d->blades[slot];
    case GRIP: return &d->grips[slot];
    case SHIELD: return &d->shields[slot];
    case ARMOR: return &d->armor[slot];
    case GEM: return &d->gems[slot];
    default: return &d->misc[slot];
    }
}

static int work_id(const vs_menu_containerData* d, int c, int slot)
{
    switch (c) {
    case WEAPON: return d->weaponBlade[slot];
    case BLADE: return d->blades[slot].id;
    case GRIP: return d->grips[slot].id;
    case SHIELD: return d->shields[slot].base.id;
    case ARMOR: return d->armor[slot].id;
    case GEM: return d->gems[slot].id;
    default: return d->misc[slot].id;
    }
}

static u_short* work_order(vs_menu_containerIndices* x, int c)
{
    switch (c) {
    case WEAPON: return x->weapons;
    case BLADE: return x->blades;
    case GRIP: return x->grips;
    case SHIELD: return x->shields;
    case ARMOR: return x->armor;
    case GEM: return x->gems;
    default: return x->misc;
    }
}

/* ---- the store ---- */

static pc_store resident;
pc_store* pc_store_resident(void) { return &resident; }

void pc_store_reset(pc_store* s)
{
    int c;
    for (c = 0; c < PC_STORE_CATEGORIES; ++c)
        s->count[c] = 0;
    s->valid = 0;
}

void pc_store_clear(pc_store* s)
{
    pc_store_reset(s);
    s->valid = 1;
}

void pc_store_copy(pc_store* to, const pc_store* from)
{
    int c, i;
    for (c = 0; c < PC_STORE_CATEGORIES; ++c) {
        for (i = 0; i < from->count[c]; ++i)
            to->item[c][i] = from->item[c][i];
        to->count[c] = from->count[c];
    }
    to->valid = from->valid;
}

int pc_store_count(const pc_store* s, int category)
{
    return category >= 0 && category < PC_STORE_CATEGORIES ? s->count[category] : 0;
}

pc_store_item* pc_store_at(const pc_store* s, int category, int index)
{
    if (category < 0 || category >= PC_STORE_CATEGORIES || index < 0 || index >= s->count[category])
        return NULL;
    return (pc_store_item*)&s->item[category][index];
}

int pc_store_push(pc_store* s, int category, const pc_store_item* item)
{
    if (category < 0 || category >= PC_STORE_CATEGORIES || s->count[category] >= PC_CTR_CAP_MAX)
        return 0;
    s->item[category][s->count[category]++] = *item;
    s->valid = 1;
    return s->count[category];
}

/* the category reference `field` of an item of category `c` points into (weapon: blade, grip, gems; shield: gems) */
static int ref_target(int c, int field)
{
    return c == WEAPON ? (field == 0 ? BLADE : field == 1 ? GRIP : GEM) : GEM;
}

static int ref_count(int c)
{
    return c == WEAPON ? 5 : c == SHIELD ? 3 : 0;
}

static int renumber(int v, int removed) /* a 1-based position after item `removed` (1-based) left */
{
    if (v == removed)
        return 0;
    return v > removed ? v - 1 : v;
}

void pc_store_remove(pc_store* s, int category, int index)
{
    int c, i, f;
    int removed = index + 1;

    if (!pc_store_at(s, category, index))
        return;
    mmove(&s->item[category][index], &s->item[category][index + 1],
        (size_t)(s->count[category] - index - 1) * sizeof(pc_store_item));
    --s->count[category];
    for (c = 0; c < PC_STORE_CATEGORIES; ++c) {
        for (i = 0; i < s->count[c]; ++i) {
            pc_store_item* it = &s->item[c][i];
            for (f = 0; f < ref_count(c); ++f)
                if (ref_target(c, f) == category)
                    it->ref[f] = renumber(it->ref[f], removed);
            if (c == BLADE || c == GRIP) {
                if (category == WEAPON)
                    it->parent = renumber(it->parent, removed);
            } else if (c == GEM) {
                if (category == (it->parent_shield ? SHIELD : WEAPON))
                    it->parent = renumber(it->parent, removed);
            }
        }
    }
}

/* ---- the working container <-> the store ---- */

static int map_pos(const int* pos, int v) /* a 1-based slot reference -> the store's position (0: none, or not placed) */
{
    if (v <= 0 || v > PC_CTR_CAP_MAX)
        return 0;
    return pos[v - 1];
}

int pc_store_from_work(pc_store* s, const void* data_, const void* indices_)
{
    const vs_menu_containerData* d = (const vs_menu_containerData*)data_;
    vs_menu_containerIndices* x = (vs_menu_containerIndices*)indices_;
    static int pos[PC_STORE_CATEGORIES][PC_CTR_CAP_MAX];   /* slot -> position (1-based), 0 not placed */
    static int order[PC_STORE_CATEGORIES][PC_CTR_CAP_MAX]; /* position - 1 -> slot */
    int n[PC_STORE_CATEGORIES];
    int c, k, i;

    pc_store_clear(s);
    mzero(pos, sizeof pos);

    /* positions first: the references need the other categories' */
    for (c = 0; c < PC_STORE_CATEGORIES; ++c) {
        n[c] = 0;
        for (k = 0; k < PC_CTR_CAP_MAX; ++k) {
            int slot = x ? work_order(x, c)[k] - 1 : k;
            if (slot < 0 || slot >= PC_CTR_CAP_MAX || work_id(d, c, slot) == 0 || pos[c][slot])
                continue;
            order[c][n[c]++] = slot;
            pos[c][slot] = n[c];
        }
    }
    for (c = 0; c < PC_STORE_CATEGORIES; ++c) {
        for (k = 0; k < n[c]; ++k) {
            int slot = order[c][k];
            pc_store_item it;
            mzero(&it, sizeof it);
            mcopy(it.rec, work_rec((vs_menu_containerData*)d, c, slot), rec_sizes[c]);
            canon(it.rec, c);
            switch (c) {
            case WEAPON:
                it.ref[0] = map_pos(pos[BLADE], d->weaponBlade[slot]);
                it.ref[1] = map_pos(pos[GRIP], d->weaponGrip[slot]);
                for (i = 0; i < PC_STORE_GEMS; ++i)
                    it.ref[2 + i] = map_pos(pos[GEM], d->weaponGems[slot][i]);
                break;
            case SHIELD:
                for (i = 0; i < PC_STORE_GEMS; ++i)
                    it.ref[i] = map_pos(pos[GEM], d->shieldGems[slot][i]);
                break;
            case BLADE:
                it.parent = map_pos(pos[WEAPON], d->bladeWeapon[slot]);
                break;
            case GRIP:
                it.parent = map_pos(pos[WEAPON], d->gripWeapon[slot]);
                break;
            case GEM: {
                int v = d->gemSet[slot];
                if (v & VS_CTR_SET_SHIELD) {
                    it.parent_shield = 1;
                    it.parent = map_pos(pos[SHIELD], v & ~VS_CTR_SET_SHIELD);
                } else {
                    it.parent = map_pos(pos[WEAPON], v);
                }
                break;
            }
            default:
                break;
            }
            pc_store_push(s, c, &it);
        }
    }
    return 0;
}

void pc_store_to_work(const pc_store* s, void* data_, void* indices_)
{
    vs_menu_containerData* d = (vs_menu_containerData*)data_;
    vs_menu_containerIndices* x = (vs_menu_containerIndices*)indices_;
    int c, i, f;

    mzero(d, sizeof *d);
    if (x)
        mzero(x, sizeof *x);
    for (c = 0; c < PC_STORE_CATEGORIES; ++c) {
        for (i = 0; i < s->count[c]; ++i) {
            const pc_store_item* it = &s->item[c][i];
            mcopy(work_rec(d, c, i), it->rec, rec_sizes[c]);
            if (x)
                work_order(x, c)[i] = (u_short)(i + 1);
            switch (c) {
            case WEAPON:
                d->weapons[i].index = (char)(i + 1);
                d->weaponBlade[i] = (u_short)it->ref[0];
                d->weaponGrip[i] = (u_short)it->ref[1];
                for (f = 0; f < PC_STORE_GEMS; ++f)
                    d->weaponGems[i][f] = (u_short)it->ref[2 + f];
                break;
            case SHIELD:
                d->shields[i].index = (char)(i + 1);
                for (f = 0; f < PC_STORE_GEMS; ++f)
                    d->shieldGems[i][f] = (u_short)it->ref[f];
                break;
            case BLADE:
                d->blades[i].index = (char)(i + 1);
                d->bladeWeapon[i] = (u_short)it->parent;
                break;
            case GRIP:
                d->grips[i].index = (u_short)(i + 1);
                d->gripWeapon[i] = (u_short)it->parent;
                break;
            case ARMOR:
                d->armor[i].index = (u_char)(i + 1);
                break;
            case GEM:
                d->gems[i].index = (short)(i + 1);
                d->gemSet[i] = it->parent ? (u_short)(it->parent | (it->parent_shield ? VS_CTR_SET_SHIELD : 0)) : 0;
                break;
            default:
                d->misc[i].index = (char)(i + 1); /* a char: the 256th is 0, as the game writes it */
                break;
            }
        }
    }
}

/* ---- the card's container section <-> the store ---- */

/* a card section as a working container: the references widened (the card's are the game's narrow bytes) */
static void card_to_work(const vs_menu_cardContainer* card, vs_menu_containerData* d)
{
    int i, j;

    mzero(d, sizeof *d);
    mcopy(d->weapons, card->weapons, sizeof card->weapons);
    mcopy(d->shields, card->shields, sizeof card->shields);
    mcopy(d->blades, card->blades, sizeof card->blades);
    mcopy(d->grips, card->grips, sizeof card->grips);
    mcopy(d->armor, card->armor, sizeof card->armor);
    mcopy(d->gems, card->gems, sizeof card->gems);
    mcopy(d->misc, card->misc, sizeof card->misc);
    for (i = 0; i < card_slots[WEAPON]; ++i) {
        d->weaponBlade[i] = d->weapons[i].blade;
        d->weaponGrip[i] = d->weapons[i].grip;
        for (j = 0; j < PC_STORE_GEMS; ++j) /* gems[3]: the QoL slots' byte, never a gem */
            d->weaponGems[i][j] = d->weapons[i].gems[j];
    }
    for (i = 0; i < card_slots[SHIELD]; ++i)
        for (j = 0; j < PC_STORE_GEMS; ++j)
            d->shieldGems[i][j] = d->shields[i].gems[j];
    for (i = 0; i < card_slots[BLADE]; ++i)
        d->bladeWeapon[i] = d->blades[i].assembledWeaponIndex;
    for (i = 0; i < card_slots[GRIP]; ++i)
        d->gripWeapon[i] = d->grips[i].assembledWeaponIndex;
    for (i = 0; i < card_slots[GEM]; ++i) {
        int v = d->gems[i].setItemIndex;
        d->gemSet[i] = (u_short)(v & gemTargetShield ? (v & 0x7F) | VS_CTR_SET_SHIELD : v);
    }
}

int pc_store_from_card(pc_store* s, const void* card)
{
    static vs_menu_containerData work;

    card_to_work((const vs_menu_cardContainer*)card, &work);
    return pc_store_from_work(s, &work, NULL);
}

/* Which items go into a card section: keep[c][i], the most that the card's arrays and the records' narrow fields hold
 * (the first limit(c) of each category), closed over what belongs together. newpos[c][i] is the 1-based position of a
 * kept item in the section. Returns the number left out. */
static int select_window(const pc_store* s, unsigned char (*keep)[PC_CTR_CAP_MAX], int (*newpos)[PC_CTR_CAP_MAX])
{
    int c, i, f, changed, out = 0;

    for (c = 0; c < PC_STORE_CATEGORIES; ++c)
        for (i = 0; i < s->count[c]; ++i)
            keep[c][i] = 1;
    do {
        changed = 0;
        for (c = 0; c < PC_STORE_CATEGORIES; ++c) { /* the first limit(c) kept items stay */
            int limit = card_slots[c] < narrow_max[c] ? card_slots[c] : narrow_max[c];
            int n = 0;
            for (i = 0; i < s->count[c]; ++i) {
                if (!keep[c][i])
                    continue;
                if (++n > limit) {
                    keep[c][i] = 0;
                    changed = 1;
                }
            }
        }
        for (c = 0; c < PC_STORE_CATEGORIES; ++c) {
            for (i = 0; i < s->count[c]; ++i) {
                const pc_store_item* it = &s->item[c][i];
                int ok = keep[c][i];
                if (!ok)
                    continue;
                if (c == WEAPON || c == SHIELD) { /* all its parts are in */
                    for (f = 0; f < ref_count(c); ++f)
                        ok = ok && (!it->ref[f] || keep[ref_target(c, f)][it->ref[f] - 1]);
                } else if (c == BLADE || c == GRIP) { /* it is part of a weapon that is in */
                    ok = !it->parent || keep[WEAPON][it->parent - 1];
                } else if (c == GEM) {
                    ok = !it->parent || keep[it->parent_shield ? SHIELD : WEAPON][it->parent - 1];
                }
                if (!ok) {
                    keep[c][i] = 0;
                    changed = 1;
                }
            }
        }
    } while (changed);
    for (c = 0; c < PC_STORE_CATEGORIES; ++c) {
        int n = 0;
        for (i = 0; i < s->count[c]; ++i) {
            if (keep[c][i])
                newpos[c][i] = ++n;
            else {
                newpos[c][i] = 0;
                ++out;
            }
        }
    }
    return out;
}

int pc_store_to_card(const pc_store* s, void* card_)
{
    static unsigned char keep[PC_STORE_CATEGORIES][PC_CTR_CAP_MAX];
    static int newpos[PC_STORE_CATEGORIES][PC_CTR_CAP_MAX];
    vs_menu_cardContainer* d = (vs_menu_cardContainer*)card_;
    int c, i, f, out = select_window(s, keep, newpos);

#define NP(cat, ref) ((ref) ? newpos[cat][(ref) - 1] : 0)
    mzero(d, sizeof *d);
    for (c = 0; c < PC_STORE_CATEGORIES; ++c) {
        for (i = 0; i < s->count[c]; ++i) {
            const pc_store_item* it = &s->item[c][i];
            int slot = newpos[c][i] - 1;
            if (!keep[c][i])
                continue;
            mcopy(card_rec(d, c, slot), it->rec, rec_sizes[c]);
            switch (c) {
            case WEAPON: {
                vs_main_inventoryWeapon* w = &d->weapons[slot];
                w->index = slot + 1;
                w->blade = NP(BLADE, it->ref[0]);
                w->grip = NP(GRIP, it->ref[1]);
                for (f = 0; f < PC_STORE_GEMS; ++f) /* 3 gem references: gems[3] is the QoL slots' byte, carried in the record */
                    w->gems[f] = NP(GEM, it->ref[2 + f]);
                break;
            }
            case SHIELD: {
                vs_main_inventoryShield* sh = &d->shields[slot];
                sh->index = slot + 1;
                for (f = 0; f < PC_STORE_GEMS; ++f)
                    sh->gems[f] = NP(GEM, it->ref[f]);
                break;
            }
            case BLADE:
                d->blades[slot].index = slot + 1;
                d->blades[slot].assembledWeaponIndex = NP(WEAPON, it->parent);
                break;
            case GRIP:
                d->grips[slot].index = slot + 1;
                d->grips[slot].assembledWeaponIndex = NP(WEAPON, it->parent);
                break;
            case ARMOR:
                d->armor[slot].index = slot + 1;
                break;
            case GEM:
                d->gems[slot].index = slot + 1;
                d->gems[slot].setItemIndex = it->parent
                    ? it->parent_shield ? (NP(SHIELD, it->parent) | gemTargetShield) : NP(WEAPON, it->parent)
                    : 0;
                break;
            default:
                d->misc[slot].index = slot + 1; /* a char: the 256th is 0, as the game writes it */
                break;
            }
        }
    }
#undef NP
    return out;
}

unsigned long long pc_store_digest(const void* card)
{
    const unsigned char* p = card;
    unsigned long long h = 1469598103934665603ULL;
    size_t i;
    for (i = 0; i < sizeof(vs_menu_cardContainer); ++i)
        h = (h ^ p[i]) * 1099511628211ULL;
    return h;
}

/* ---- the native format ---- */

static unsigned char* put(unsigned char* o, unsigned long long v, int n)
{
    int i;
    for (i = 0; i < n; ++i)
        *o++ = (unsigned char)(v >> (8 * i));
    return o;
}

static unsigned long long get(const unsigned char* p, int n)
{
    unsigned long long v = 0;
    int i;
    for (i = 0; i < n; ++i)
        v |= (unsigned long long)p[i] << (8 * i);
    return v;
}

enum { ITEM_BYTES = PC_STORE_REC + 7 * 4, HEADER_BYTES = 4 + 4 + 8 + 7 * 4 };

size_t pc_store_serialize(const pc_store* s, unsigned long long digest, unsigned char* out, size_t cap)
{
    size_t need = HEADER_BYTES;
    int c, i, f;
    unsigned char* o;

    for (c = 0; c < PC_STORE_CATEGORIES; ++c)
        need += (size_t)s->count[c] * ITEM_BYTES;
    if (!out || cap < need)
        return need;
    o = out;
    mcopy(o, "RCTR", 4);
    o += 4;
    o = put(o, PC_STORE_VERSION, 4);
    o = put(o, digest, 8);
    for (c = 0; c < PC_STORE_CATEGORIES; ++c)
        o = put(o, (unsigned)s->count[c], 4);
    for (c = 0; c < PC_STORE_CATEGORIES; ++c) {
        for (i = 0; i < s->count[c]; ++i) {
            const pc_store_item* it = &s->item[c][i];
            mcopy(o, it->rec, PC_STORE_REC);
            o += PC_STORE_REC;
            for (f = 0; f < 5; ++f)
                o = put(o, (unsigned)it->ref[f], 4);
            o = put(o, (unsigned)it->parent, 4);
            o = put(o, (unsigned)it->parent_shield, 4);
        }
    }
    return need;
}

/* the item at `p` of category c: its references and parent, the values the file holds */
static void item_refs(const unsigned char* p, int c, int* ref, int* parent, int* parent_shield)
{
    int f;
    (void)c;
    p += PC_STORE_REC;
    for (f = 0; f < 5; ++f, p += 4)
        ref[f] = (int)get(p, 4);
    *parent = (int)get(p, 4);
    *parent_shield = (int)get(p + 4, 4);
}

int pc_store_deserialize(pc_store* s, const unsigned char* in, size_t len, unsigned long long* digest)
{
    int c, i, f;
    const unsigned char* p;
    size_t need = HEADER_BYTES;
    int counts[PC_STORE_CATEGORIES];

    if (len < HEADER_BYTES || in[0] != 'R' || in[1] != 'C' || in[2] != 'T' || in[3] != 'R')
        return -1;
    if (get(in + 4, 4) != PC_STORE_VERSION)
        return -2;
    for (c = 0; c < PC_STORE_CATEGORIES; ++c) {
        unsigned long long n = get(in + 16 + 4 * c, 4);
        if (n > PC_CTR_CAP_MAX)
            return -3;
        counts[c] = (int)n;
        need += (size_t)n * ITEM_BYTES;
    }
    if (len < need)
        return -1;
    /* references: inside the arrays they name (checked before anything is replaced) */
    p = in + HEADER_BYTES;
    for (c = 0; c < PC_STORE_CATEGORIES; ++c) {
        for (i = 0; i < counts[c]; ++i, p += ITEM_BYTES) {
            int ref[5], parent, parent_shield;
            item_refs(p, c, ref, &parent, &parent_shield);
            for (f = 0; f < ref_count(c); ++f)
                if (ref[f] < 0 || ref[f] > counts[ref_target(c, f)])
                    return -3;
            if ((c == BLADE || c == GRIP) && (parent < 0 || parent > counts[WEAPON]))
                return -3;
            if (c == GEM && (parent < 0 || parent > counts[parent_shield ? SHIELD : WEAPON]))
                return -3;
        }
    }
    pc_store_reset(s);
    p = in + HEADER_BYTES;
    for (c = 0; c < PC_STORE_CATEGORIES; ++c) {
        for (i = 0; i < counts[c]; ++i, p += ITEM_BYTES) {
            pc_store_item it;
            mcopy(it.rec, p, PC_STORE_REC);
            item_refs(p, c, it.ref, &it.parent, &it.parent_shield);
            pc_store_push(s, c, &it);
        }
    }
    s->valid = 1;
    if (digest)
        *digest = get(in + 8, 8);
    return 0;
}
