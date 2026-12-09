/* The native Container screen's data operations (pc/src/ui/container_ops.c,
 * MENUD 234.c ported) without the game: golden vectors for the misc merge
 * and pour (to 100, the overflow, both directions), the weapon and shield
 * remaps (assembledWeaponIndex, setItemIndex, | 0x80), gems[3] never taken
 * for a gem, defragment (append, idempotence), the capacities (container
 * 32/64/64/32/64/192/256, bag 8/16/16/8/16/48/64, the 64-entry transfer
 * list), the misc full-merge exception, sorts (ties stable, negated keys),
 * the three discards, staging round trips and the commit. */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include "../../pc/src/game/BATTLE/BATTLE.PRG/func_8006B57C_t.h"
#include "container_ops.h"
#include "container_move.h"
#include "container_store.h"
#include "name_sort.h"

static int failures;
#define CHECK(cond, ...)                                                                                     \
    do {                                                                                                     \
        if (!(cond)) {                                                                                       \
            ++failures;                                                                                      \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);                                             \
            fprintf(stderr, __VA_ARGS__);                                                                    \
            fputc('\n', stderr);                                                                             \
        }                                                                                                    \
    } while (0)

static const u_char bag_caps[7] = VS_INVENTORY_CAPACITIES; /* (-DVS_BIG_INVENTORY=1: the bigger bag's) */
static vs_main_inventoryIndices_t bag_idx;
static u_char* bag_indices[7];
static vs_main_inventory_t bag;
static vs_menu_inventoryStorage_t* st;

/* a fake stat: the weapon's name[0], a shield's base.strength, an equipment record's own first byte */
static int weapon_stat(void* u, vs_menu_containerData* c, int slot, int stat)
{
    (void)u;
    return stat == 0 ? -(int)(u_char)c->weapons[slot].name[0] : (u_char)c->weapons[slot].name[1];
}
static int shield_stat(void* u, vs_menu_containerData* c, int slot, int stat)
{
    (void)u, (void)stat;
    return c->shields[slot].base.strength;
}
static int equip_stat(void* u, vs_menu_containerData* c, int category, int slot, int stat)
{
    (void)u, (void)stat;
    if (category == 1)
        return c->blades[slot].strength;
    if (category == 5)
        return -c->gems[slot].id; /* negated: ascending */
    return 0;
}

/* a fake name: a weapon's own (its bytes as text), else a table by the record's id */
static const char* const fake_names[] = { "", "Zed", "apple", "Banana", "APPLE", "\xC3\xA9" "clair", "Eclair" };
static void item_name(void* u, vs_menu_containerData* c, int category, int slot, char* out, int cap)
{
    int id = 0;
    (void)u;
    switch (category) {
    case 0: snprintf(out, cap, "%.24s", c->weapons[slot].name); return;
    case 1: id = c->blades[slot].id; break;
    case 2: id = c->grips[slot].id; break;
    case 3: id = c->shields[slot].base.id; break;
    case 4: id = c->armor[slot].id; break;
    case 5: id = c->gems[slot].id; break;
    default: id = c->misc[slot].id; break;
    }
    snprintf(out, cap, "%s", fake_names[id]);
}

static pc_ctr ctx(int mode)
{
    pc_ctr c;
    memset(&c, 0, sizeof c);
    c.st = st;
    c.mode = mode;
    c.src = mode ? &st->gadgetBag : &st->container;
    c.dst = mode ? &st->container : &st->gadgetBag;
    c.bag_caps = bag_caps;
    c.bag_indices = bag_indices;
    c.bag = &bag;
    c.weapon_stat = weapon_stat;
    c.shield_stat = shield_stat;
    c.equip_stat = equip_stat;
    c.item_name = item_name;
    return c;
}

static void reset(void)
{
    memset(st, 0, sizeof *st);
    memset(&bag, 0, sizeof bag);
    memset(&bag_idx, 0, sizeof bag_idx);
}

static void misc(vs_menu_container* k, int slot, int id, int count)
{
    k->data.misc[slot].id = id;
    k->data.misc[slot].count = count;
    k->data.misc[slot].index = slot + 1;
    pc_ctr_defragment(6, k);
}

/* a weapon in container slots: weapon w, blade b, grip g, gems at gem slots g0, g1 (0: none) */
static void weapon(vs_menu_container* k, int w, int b, int g, int g0, int g1, int slots)
{
    vs_menu_containerData* d = &k->data;
    d->weapons[w].index = w + 1;
    d->weaponBlade[w] = b + 1;
    d->weaponGrip[w] = g + 1;
    d->blades[b].id = 3;
    d->bladeWeapon[b] = w + 1;
    d->blades[b].index = b + 1;
    d->grips[g].id = 40;
    d->grips[g].gemSlots = slots;
    d->gripWeapon[g] = w + 1;
    d->grips[g].index = g + 1;
    if (g0) {
        d->weaponGems[w][0] = g0 + 1;
        d->gems[g0].id = 270;
        d->gemSet[g0] = w + 1;
    }
    if (g1) {
        d->weaponGems[w][1] = g1 + 1;
        d->gems[g1].id = 271;
        d->gemSet[g1] = w + 1;
    }
    memcpy(d->weapons[w].name, "Sword", 6);
}

static void test_layout(void)
{
    CHECK(sizeof(vs_menu_cardContainer) == 0x3C00, "the card's container section is 0x3C00 (%#zx)", sizeof(vs_menu_cardContainer));
    CHECK(sizeof(vs_main_inventory_t) == VS_INVENTORY_BYTES, "the bag %#x (%#zx)", VS_INVENTORY_BYTES, sizeof(vs_main_inventory_t));
    CHECK(pc_ctr_slots(0) == VS_MENU_CONTAINER_SLOTS && pc_ctr_slots(6) == 999 && pc_ctr_slots(7) == 2, "999 slots, the Manage entry 2");
    CHECK(pc_ctr_indices(6, &st->container) == st->container.indices.misc, "the misc list's offset (six lists of 999 before it)");
    CHECK(pc_ctr_indices(3, &st->container) == st->container.indices.shields, "the shields' list follows the grips'");
}

static void test_misc(void)
{
    pc_ctr c;
    int r;
    /* merge to 100 with the overflow, both directions (state 6) */
    for (int order = 0; order < 2; ++order) {
        reset();
        c = ctx(0);
        misc(&st->container, 0, 330, order ? 70 : 95);
        misc(&st->container, 1, 330, order ? 95 : 70);
        pc_ctr_merge_or_swap(&c, 6, 1, 2); /* row 1 picked first, row 2 second */
        CHECK(st->container.data.misc[0].count == 100 && st->container.data.misc[1].count == 65,
            "merge %d: first 100, second the overflow 65 (%d, %d)", order, st->container.data.misc[0].count,
            st->container.data.misc[1].count);
    }
    reset();
    c = ctx(0);
    misc(&st->container, 0, 330, 30);
    misc(&st->container, 1, 330, 40);
    pc_ctr_merge_or_swap(&c, 6, 2, 1);
    CHECK(st->container.data.misc[1].count == 70 && st->container.data.misc[0].id == 0
              && st->container.data.misc[0].index == 1,
        "merge under 100: the first picked holds 70, the second cleared (%d / id %d)", st->container.data.misc[1].count,
        st->container.data.misc[0].id);
    /* different ids swap the index entries */
    reset();
    c = ctx(0);
    misc(&st->container, 0, 330, 3);
    misc(&st->container, 1, 331, 4);
    pc_ctr_merge_or_swap(&c, 6, 1, 2);
    CHECK(st->container.indices.misc[0] == 2 && st->container.indices.misc[1] == 1 && st->container.data.misc[0].count == 3,
        "different items swap (indices %d %d)", st->container.indices.misc[0], st->container.indices.misc[1]);
    /* pour: 70 onto a 60 stack -> 100 and a new stack of 30 */
    reset();
    misc(&st->gadgetBag, 0, 330, 60);
    misc(&st->container, 4, 330, 70);
    r = pc_ctr_copy_item(PC_CTR_COPY | 6, &st->gadgetBag.data, 4, &st->container.data);
    CHECK(r == 2 && st->gadgetBag.data.misc[0].count == 100 && st->gadgetBag.data.misc[1].count == 30
              && st->gadgetBag.data.misc[1].id == 330,
        "pour 70 onto 60: 100 + 30 in slot 2 (r %d, %d, %d)", r, st->gadgetBag.data.misc[0].count,
        st->gadgetBag.data.misc[1].count);
    /* the test mode changes nothing and says the remainder needs a slot */
    reset();
    misc(&st->gadgetBag, 0, 330, 60);
    misc(&st->container, 4, 330, 30);
    r = pc_ctr_copy_item(6, &st->gadgetBag.data, 4, &st->container.data);
    CHECK(r == 1 && st->gadgetBag.data.misc[0].count == 60, "test: 30 onto 60 merges whole (r %d), nothing written", r);
    r = pc_ctr_copy_item(PC_CTR_COPY | 6, &st->gadgetBag.data, 4, &st->container.data);
    CHECK(r == 1 && st->gadgetBag.data.misc[0].count == 90, "copy: 30 onto 60 -> 90 (r %d)", r);
    /* 999 misc stacks: a new stack has no room (the 256th, 257th ... are as good as the first) */
    reset();
    for (int i = 0; i < 999; ++i)
        st->gadgetBag.data.misc[i].id = 400 + (i & 7), st->gadgetBag.data.misc[i].count = 100;
    misc(&st->container, 0, 330, 5);
    CHECK(pc_ctr_copy_item(PC_CTR_COPY | 6, &st->gadgetBag.data, 0, &st->container.data) == 0, "misc cap 999: no room");
    st->gadgetBag.data.misc[998].id = 0;
    CHECK(pc_ctr_copy_item(PC_CTR_COPY | 6, &st->gadgetBag.data, 0, &st->container.data) == 999 && st->gadgetBag.data.misc[998].id == 330,
        "one slot free at 999: the new stack goes to slot 999");
}

/* the working container never carries the game's narrow reference bytes in its records: they read 0 */
static int narrow_clean(const vs_menu_containerData* d)
{
    for (int i = 0; i < VS_MENU_CONTAINER_SLOTS; ++i) {
        if (d->weapons[i].blade || d->weapons[i].grip || d->weapons[i].gems[0] || d->weapons[i].gems[1] || d->weapons[i].gems[2]
            || d->shields[i].gems[0] || d->shields[i].gems[1] || d->shields[i].gems[2] || d->blades[i].assembledWeaponIndex
            || d->grips[i].assembledWeaponIndex || d->gems[i].setItemIndex)
            return 0;
    }
    return 1;
}

static void test_weapon_shield(void)
{
    pc_ctr c;
    int r;
    reset();
    weapon(&st->container, 2, 5, 3, 7, 9, 3);
    st->container.data.weapons[2].gems[3] = 0x42; /* the QoL slot byte: never a gem index */
    r = pc_ctr_copy_item(PC_CTR_COPY | 0, &st->gadgetBag.data, 2, &st->container.data);
    vs_menu_containerData* t = &st->gadgetBag.data;
    CHECK(r == 1 && t->weapons[0].index == 1 && t->weaponBlade[0] == 1 && t->weaponGrip[0] == 1,
        "weapon copied to slot 1 with its blade and grip (r %d, blade %d grip %d)", r, t->weaponBlade[0], t->weaponGrip[0]);
    CHECK(t->bladeWeapon[0] == 1 && t->gripWeapon[0] == 1, "blade / grip weapon = the new weapon (%d %d)", t->bladeWeapon[0],
        t->gripWeapon[0]);
    CHECK(t->weaponGems[0][0] == 1 && t->weaponGems[0][1] == 2 && t->gemSet[0] == 1 && t->gemSet[1] == 1 && t->gems[0].id == 270
              && t->gems[1].id == 271,
        "gems copied, set in the weapon (%d %d / %d %d)", t->weaponGems[0][0], t->weaponGems[0][1], t->gemSet[0], t->gemSet[1]);
    CHECK(t->weapons[0].gems[3] == 0 && pc_ctr_count(5, t) == 2,
        "gems[3] is not a gem (3 gem references): %d, gems %d", t->weapons[0].gems[3], pc_ctr_count(5, t));
    CHECK(memcmp(t->weapons[0].name, "Sword", 6) == 0, "the name copied");
    CHECK(narrow_clean(t), "the records' narrow reference bytes stay clear");
    /* the weapon cleared with its parts; the QoL byte's gem 0x41 untouched */
    st->container.data.gems[0x41].id = 299;
    pc_ctr_init_object(0, 2, &st->container.data);
    CHECK(pc_ctr_count(0, &st->container.data) == 0 && pc_ctr_count(1, &st->container.data) == 0
              && pc_ctr_count(2, &st->container.data) == 0 && pc_ctr_count(5, &st->container.data) == 1
              && st->container.data.weapons[2].index == 3 && st->container.data.weaponGems[2][0] == 0,
        "init: the weapon, its blade, grip and gems cleared (gem 0x41 kept), index = slot + 1");
    /* a weapon without a blade is cleared without touching slot -1 */
    pc_ctr_init_object(0, 4, &st->container.data);
    /* shield: gems set with the shield flag */
    reset();
    st->gadgetBag.data.shields[1].base.id = 100;
    st->gadgetBag.data.shields[1].base.gemSlots = 2;
    st->gadgetBag.data.shieldGems[1][0] = 4;
    st->gadgetBag.data.gems[3].id = 272;
    st->gadgetBag.data.gemSet[3] = 2 | VS_CTR_SET_SHIELD;
    r = pc_ctr_copy_item(PC_CTR_COPY | 3, &st->container.data, 1, &st->gadgetBag.data);
    t = &st->container.data;
    CHECK(r == 1 && t->shieldGems[0][0] == 1 && t->gemSet[0] == (1 | VS_CTR_SET_SHIELD) && t->gems[0].id == 272,
        "shield copied, its gem set in shield 1 (%#x)", t->gemSet[0]);
    CHECK(pc_ctr_parent(5, 0, t) == 0 && pc_ctr_set_shield(5, 0, t) == 1, "a shield's gem: no parent weapon, shield 1");
    /* capacities (container): the setting is the limit: 32 weapons */
    reset();
    pc_container_capacity = 32;
    weapon(&st->gadgetBag, 0, 0, 0, 1, 0, 3);
    for (int i = 0; i < 32; ++i)
        st->container.data.weaponBlade[i] = 1;
    CHECK(pc_ctr_copy_item(PC_CTR_COPY | 0, &st->container.data, 0, &st->gadgetBag.data) == 0, "32 weapons: no room");
    memset(&st->container, 0, sizeof st->container);
    pc_container_capacity = 64;
    for (int i = 0; i < 64; ++i)
        st->container.data.blades[i].id = 1;
    CHECK(pc_ctr_copy_item(0, &st->container.data, 0, &st->gadgetBag.data) == 0, "64 blades: no room for a weapon");
    memset(&st->container, 0, sizeof st->container);
    pc_container_capacity = 192;
    for (int i = 0; i < 192; ++i)
        st->container.data.gems[i].id = 262;
    CHECK(pc_ctr_copy_item(0, &st->container.data, 0, &st->gadgetBag.data) == 0, "192 gems: no room for a gemmed weapon");
    st->container.data.gems[191].id = 0;
    CHECK(pc_ctr_copy_item(0, &st->container.data, 0, &st->gadgetBag.data) == 1, "191 gems: room for one more gem");
    pc_container_capacity = PC_CTR_CAP_DEFAULT;
    (void)c;

    /* past a byte: weapon 300 of 999 with blade 700, grip 800, gems 650 and 950, copied across and back */
    reset();
    weapon(&st->container, 299, 699, 799, 649, 949, 3);
    r = pc_ctr_copy_item(PC_CTR_COPY | 0, &st->gadgetBag.data, 299, &st->container.data);
    t = &st->gadgetBag.data;
    CHECK(r == 1 && t->weaponBlade[0] == 1 && t->bladeWeapon[0] == 1 && t->gripWeapon[0] == 1 && t->gemSet[1] == 1,
        "a weapon at slot 300 copies with parts from slots 700, 800, 650 and 950 (r %d)", r);
    r = pc_ctr_copy_item(PC_CTR_COPY | 0, &st->container.data, 0, &st->gadgetBag.data); /* and back: first free slot */
    CHECK(r == 1 && st->container.data.weaponBlade[0] == 1 && st->container.data.weaponGems[0][1] == 2, "and back (r %d)", r);
    memset(&st->container, 0, sizeof st->container);
    st->gadgetBag.data.armor[0].id = 5;
    for (int i = 0; i < 300; ++i)
        CHECK(pc_ctr_copy_item(PC_CTR_COPY | 4, &st->container.data, 0, &st->gadgetBag.data) == i + 1, "armor %d goes to slot %d", i, i + 1);
    CHECK(pc_ctr_count(4, &st->container.data) == 300 && pc_ctr_empty_slot(4, &st->container.data) == 300,
        "300 armor: the next free slot is the 301st");
    /* a gem set in shield 200 (past 127) carries its link; the weapon flag is not mistaken for it */
    memset(&st->container, 0, sizeof st->container);
    memset(&st->gadgetBag, 0, sizeof st->gadgetBag);
    st->container.data.shields[199].base.id = 100;
    st->container.data.shields[199].base.gemSlots = 1;
    st->container.data.shieldGems[199][0] = 300;
    st->container.data.gems[299].id = 273;
    st->container.data.gemSet[299] = 200 | VS_CTR_SET_SHIELD;
    CHECK(pc_ctr_set_shield(5, 299, &st->container.data) == 200 && pc_ctr_parent(5, 299, &st->container.data) == 0,
        "a gem set in shield 200: the shield, no weapon");
    r = pc_ctr_copy_item(PC_CTR_COPY | 3, &st->gadgetBag.data, 199, &st->container.data);
    CHECK(r == 1 && st->gadgetBag.data.shieldGems[0][0] == 1 && st->gadgetBag.data.gemSet[0] == (1 | VS_CTR_SET_SHIELD),
        "the shield 200 and its gem copy with the link renumbered (r %d)", r);
    st->container.data.gemSet[299] = 200; /* a weapon 200 (the old 0x80 bit would read it as a shield) */
    CHECK(pc_ctr_parent(5, 299, &st->container.data) == 200 && pc_ctr_set_shield(5, 299, &st->container.data) == 0,
        "a gem set in weapon 200: the weapon, no shield");
}

static void test_defragment(void)
{
    reset();
    vs_menu_container* k = &st->container;
    k->data.armor[5].id = 1;
    k->data.armor[2].id = 2;
    k->data.armor[9].id = 3;
    k->indices.armor[0] = 10; /* listed */
    k->indices.armor[3] = 8;  /* a dead entry: armor 8 is empty */
    pc_ctr_defragment(4, k);
    CHECK(k->indices.armor[0] == 10 && k->indices.armor[1] == 3 && k->indices.armor[2] == 6 && k->indices.armor[3] == 0,
        "defragment: dead out, compacted, the missing appended in slot order (%d %d %d %d)", k->indices.armor[0],
        k->indices.armor[1], k->indices.armor[2], k->indices.armor[3]);
    u_short before[64];
    memcpy(before, k->indices.armor, sizeof before);
    pc_ctr_defragment(4, k);
    CHECK(!memcmp(before, k->indices.armor, sizeof before), "defragment is idempotent");
}

static void test_staging(void)
{
    pc_ctr c;
    reset();
    /* Remove: container weapon (2 gems) staged, then misc */
    weapon(&st->container, 3, 6, 2, 10, 11, 3);
    pc_ctr_defragment(0, &st->container);
    misc(&st->container, 7, 330, 70);
    misc(&st->gadgetBag, 0, 330, 60);
    c = ctx(0);
    CHECK(pc_ctr_fits(&c, 0, 3) == 0, "a weapon fits an empty bag (%d)", pc_ctr_fits(&c, 0, 3));
    pc_ctr_stage(&c, 0, 3);
    pc_ctr_transfer_clean(&c);
    CHECK(pc_ctr_transfer_count(&c) == 5, "staged weapon: 1 + blade + grip + 2 gems entries (%d)",
        pc_ctr_transfer_count(&c));
    CHECK(pc_ctr_count(0, &st->container.data) == 0 && pc_ctr_count(0, &st->stagedTransfer) == 1,
        "the source's weapon moved to staging");
    pc_ctr_stage(&c, 6, 7);
    pc_ctr_transfer_clean(&c);
    CHECK(pc_ctr_misc_count(&c) == 2 && st->transferPreview.misc[0].count == 100 && st->transferPreview.misc[1].count == 30,
        "the misc simulation: 60 + 70 -> 100 and 30, 2 stacks (vs_menu_containerTransferredMiscCount %d)", pc_ctr_misc_count(&c));
    /* unstage the misc (entry 5) and stage it again */
    pc_ctr_unstage(&c, 5);
    pc_ctr_transfer_clean(&c);
    CHECK(pc_ctr_transfer_count(&c) == 5 && pc_ctr_count(6, &st->container.data) == 1, "unstaged: back in the source");
    pc_ctr_defragment(6, &st->container);
    pc_ctr_stage(&c, 6, st->container.indices.misc[0] - 1);
    pc_ctr_transfer_clean(&c);
    /* rows of the transfer list: the weapon's parts locked */
    int cat[64], slot[64], flags[64];
    int n = pc_ctr_rows(&c, 7, cat, slot, flags, 64);
    int locked = 0;
    for (int i = 0; i < n; ++i)
        locked += (flags[i] & PC_CTR_ROW_LOCKED) != 0;
    CHECK(n == 6 && locked == 4, "tab 7: 6 rows, the weapon's 4 parts locked (%d, %d)", n, locked);
    pc_ctr_commit(&c);
    vs_menu_containerData* b = &st->gadgetBag.data;
    CHECK(st->itemsToTransfer[0] == 0 && pc_ctr_count(0, b) == 1 && pc_ctr_count(1, b) == 1 && pc_ctr_count(5, b) == 2
              && b->misc[0].count == 100 && b->misc[1].count == 30 && b->weaponBlade[0] == 1
              && b->bladeWeapon[0] == 1,
        "commit: the weapon with its parts and the misc in the bag, the list empty");
    CHECK(st->gadgetBag.indices.weapons[0] == 1 && st->gadgetBag.indices.misc[1] == 2, "commit: the destination defragmented");
    /* bag caps in Remove mode: 8 weapons (the bigger bag's 16) */
    reset();
    for (int i = 0; i < VS_INVENTORY_WEAPONS; ++i)
        st->gadgetBag.data.weaponBlade[i] = 1;
    weapon(&st->container, 0, 0, 0, 0, 0, 2);
    c = ctx(0);
    CHECK(pc_ctr_fits(&c, 0, 0) == 2, "Remove: the bag's 8 weapons: no room (2)");
    c = ctx(1); /* Store: the container's 32 */
    CHECK(pc_ctr_over(&c, 0, 1) == 0, "Store: the container's 32 weapons have room");
    /* the 64-entry transfer list */
    reset();
    for (int i = 0; i < 63; ++i)
        st->itemsToTransfer[i] = PC_CTR_ENTRY(4, 0);
    weapon(&st->container, 0, 0, 0, 0, 0, 2);
    c = ctx(0);
    CHECK(pc_ctr_fits(&c, 0, 0) == 1, "63 entries + a weapon (2 + parts) passes 64: 1");
    st->container.data.armor[0].id = 5;
    CHECK(pc_ctr_fits(&c, 4, 0) == 0, "63 entries + an armor fits");
}

static void test_actions(void)
{
    pc_ctr c;
    pc_ctr_actions a;
    /* the misc full-merge exception: 64 staged, the item merges whole into staged stacks */
    reset();
    for (int i = 0; i < 64; ++i)
        st->stagedTransfer.misc[i].id = 330 + (i == 0 ? 0 : 1), st->stagedTransfer.misc[i].count = i == 0 ? 50 : 100;
    for (int i = 0; i < 64; ++i)
        st->itemsToTransfer[i] = PC_CTR_ENTRY(6, i);
    misc(&st->container, 0, 330, 40);
    c = ctx(1); /* Store: bag misc to the container */
    st->container.data.misc[0].id = 0;
    misc(&st->gadgetBag, 0, 330, 40);
    c = ctx(1);
    pc_ctr_build_actions(&c, 6, 1, &a);
    CHECK(a.kind[0] == PC_CTR_ACT_TRANSFER && a.enabled[0], "64 staged, 40 onto a staged 50: merges whole, allowed");
    st->gadgetBag.data.misc[0].count = 60;
    pc_ctr_build_actions(&c, 6, 1, &a);
    CHECK(!a.enabled[0] && a.reason[0] == 0x82 && a.reason_menu[0] == 1,
        "64 staged, 60 onto a staged 50: maxItemsSelected (0x82) (%d %#x)", a.enabled[0], a.reason[0]);
    CHECK(a.count == 4 && a.kind[1] == PC_CTR_ACT_DISCARD && a.kind[2] == PC_CTR_ACT_DISCARD_ALL
              && a.kind[3] == PC_CTR_ACT_SORT,
        "misc: Store, Discard, Discard all, Sort (%d)", a.count);
    /* a key: storingProhibited, cannotDiscard */
    st->gadgetBag.data.misc[0].id = 0x1CA;
    pc_ctr_build_actions(&c, 6, 1, &a);
    CHECK(!a.enabled[0] && a.reason[0] == 0x33 && !a.enabled[1] && a.reason[1] == 666 && !a.enabled[2],
        "a key: no transfer (0x33), no discard (666), no discard all");
    /* an equipped weapon; a blade of it (Search on, Discard off: equipped) */
    reset();
    weapon(&st->gadgetBag, 0, 0, 0, 1, 0, 3);
    st->gadgetBag.data.weapons[0].isEquipped = 1;
    pc_ctr_defragment(0, &st->gadgetBag);
    pc_ctr_defragment(1, &st->gadgetBag);
    c = ctx(1);
    pc_ctr_build_actions(&c, 0, 1, &a);
    CHECK(!a.enabled[0] && a.reason[0] == 0x4A && a.count == 3 && !a.enabled[1] && a.reason[1] == 664,
        "an equipped weapon: no transfer (0x4A), no discard (664)");
    pc_ctr_build_actions(&c, 1, 1, &a);
    CHECK(!a.enabled[0] && a.reason[0] == 4 && a.reason_menu[0] == 2 && a.kind[1] == PC_CTR_ACT_SEARCH
              && a.enabled[1] && !a.enabled[2] && a.reason[2] == 664,
        "an equipped weapon's blade: itemIsEquipped (index 4), Search, no discard");
    st->gadgetBag.data.weapons[0].isEquipped = 0;
    pc_ctr_build_actions(&c, 1, 1, &a);
    CHECK(a.reason[0] == 5 && a.reason[2] == 665, "a combined blade: itemIsCombined (index 5), discard 665");
}

static void test_sort_discard(void)
{
    pc_ctr c;
    const char* stats;
    reset();
    c = ctx(0);
    misc(&st->container, 0, 335, 5);
    misc(&st->container, 1, 331, 9);
    misc(&st->container, 2, 335, 7);
    misc(&st->container, 3, 333, 9);
    CHECK(pc_ctr_sort_stats(6, &stats) == 3 && stats[1] == 56 && stats[2] == PC_SORT_NAME, "misc sorts: id, QUANTITY (56), By name");
    pc_ctr_sort(&c, 6, 0); /* by id: ascending (negated), ties in list order */
    u_short* m = st->container.indices.misc;
    CHECK(m[0] == 2 && m[1] == 4 && m[2] == 1 && m[3] == 3, "by id: 331, 333, 335 (slot 1), 335 (slot 3): %d %d %d %d",
        m[0], m[1], m[2], m[3]);
    pc_ctr_sort(&c, 6, 1); /* quantity: descending, stable */
    CHECK(m[0] == 2 && m[1] == 4 && m[2] == 3 && m[3] == 1, "by quantity: 9 (331), 9 (333), 7, 5: %d %d %d %d", m[0],
        m[1], m[2], m[3]);
    /* weapons through the stat callback: stat 0 negated (ascending) */
    for (int i = 0; i < 3; ++i) {
        weapon(&st->container, i, i, i, 0, 0, 2);
        st->container.data.weapons[i].name[0] = "CAB"[i];
    }
    pc_ctr_defragment(0, &st->container);
    pc_ctr_sort(&c, 0, 0);
    u_short* w = st->container.indices.weapons;
    CHECK(w[0] == 2 && w[1] == 3 && w[2] == 1, "weapons by a negated key: A, B, C (%d %d %d)", w[0], w[1], w[2]);
    /* gems (equipment sort, entry 0 = STR) */
    st->container.data.gems[4].id = 262, st->container.data.gems[9].id = 262, st->container.data.gems[2].id = 261;
    pc_ctr_defragment(5, &st->container);
    pc_ctr_sort(&c, 5, 0);
    u_short* g = st->container.indices.gems;
    CHECK(g[0] == 3 && g[1] == 5 && g[2] == 10, "gems by -id: 261, then the two 262 in list order (%d %d %d)", g[0],
        g[1], g[2]);
    /* discards */
    pc_ctr_discard(&c, 6, 0, 1, 2);
    CHECK(st->container.data.misc[0].count == 3, "discard 2 of 5: 3 left");
    pc_ctr_discard(&c, 6, 0, 1, 3);
    CHECK(st->container.data.misc[0].id == 0 && st->container.data.misc[0].index == 1, "discard the whole stack: cleared");
    pc_ctr_discard(&c, 6, 1, 2, 0);
    CHECK(st->container.data.misc[1].id == 0, "discard all: cleared");
    pc_ctr_discard(&c, 0, 1, 0, 0);
    CHECK(st->container.data.weaponBlade[1] == 0 && st->container.data.blades[1].id == 0, "discard a weapon: its parts too");
}

/* By name, 1..: ids 1..6 in this order of the list; every category */
static void set_name_record(vs_menu_containerData* d, int category, int slot, int id)
{
    switch (category) {
    case 0: snprintf(d->weapons[slot].name, sizeof d->weapons[slot].name, "%s", fake_names[id]); break;
    case 1: d->blades[slot].id = id; break;
    case 2: d->grips[slot].id = id; break;
    case 3: d->shields[slot].base.id = id; break;
    case 4: d->armor[slot].id = id; break;
    case 5: d->gems[slot].id = id; break;
    default: d->misc[slot].id = id; break;
    }
}

static int key_mod(void* u, int id, char* out, int cap)
{
    (void)u;
    snprintf(out, cap, "n%03d", id % 50);
    return 0;
}
static void key_mod_fn(void* u, int id, char* out, int cap) { key_mod(u, id, out, cap); }

static void test_name_sort(void)
{
    static const int order[6] = { 5, 1, 4, 3, 2, 6 };
    static const int want[6] = { 4, 2, 3, 6, 1, 5 }; /* apple = APPLE (list order), Banana, Eclair, Zed, eclair */
    pc_ctr c;
    const char* stats;
    reset();
    c = ctx(0);
    for (int cat = 0; cat < 7; ++cat) {
        u_short* list = pc_ctr_indices(cat, &st->container);
        int n = pc_ctr_sort_stats(cat, &stats);
        CHECK(n > 0 && stats[n - 1] == PC_SORT_NAME, "category %d: By name is the sort list's last row", cat);
        for (int i = 0; i < 6; ++i) {
            /* slots in reverse of the list, so the list order is not the slot order */
            set_name_record(&st->container.data, cat, 5 - i, order[i]);
            list[i] = 6 - i;
        }
        pc_ctr_sort(&c, cat, n - 1);
        for (int i = 0; i < 6; ++i) {
            int slot = list[i] - 1, id = 0;
            char nm[64];
            item_name(0, &st->container.data, cat, slot, nm, sizeof nm);
            for (id = 1; id < 7; ++id)
                if (!strcmp(nm, fake_names[id]) && (cat != 0 || id == want[i]))
                    break;
            CHECK(id < 7 && id == want[i], "category %d row %d: id %d, want %d (%s)", cat, i, id, want[i], nm);
        }
        CHECK(list[6] == 0, "category %d: the rest of the list stays empty", cat);
        /* stable: sorting again changes nothing */
        u_short again[8];
        memcpy(again, list, sizeof again);
        pc_ctr_sort(&c, cat, n - 1);
        CHECK(!memcmp(again, list, sizeof again), "category %d: a second sort by name keeps the order", cat);
    }
    /* past 256 rows (the grown containers): ties keep their order, a gapped list packs */
    {
        enum { N = 1000 };
        static int ids[N];
        static unsigned short list[N + 20];
        for (int i = 0; i < N; ++i)
            ids[i] = N - i; /* descending */
        CHECK(pc_name_sort(ids, N, key_mod_fn, 0), "1000 rows sorted");
        for (int i = 1; i < N; ++i) {
            int a = ids[i - 1] % 50, b = ids[i] % 50;
            CHECK(a < b || (a == b && ids[i - 1] > ids[i]), "row %d: key order, ties as they were (%d, %d)", i,
                ids[i - 1], ids[i]);
            if (failures > 8)
                break;
        }
        for (int i = 0; i < N + 20; ++i)
            list[i] = i % 3 == 1 ? 0 : (unsigned short)(i + 1);
        CHECK(pc_name_sort_u16(list, N + 20, key_mod_fn, 0), "a gapped list sorted");
        int used = 0;
        for (int i = 0; i < N + 20; ++i)
            used += list[i] != 0;
        CHECK(list[used - 1] != 0 && (used == N + 20 || list[used] == 0), "the sorted entries are packed to the front");
    }
}

static void test_bag(void)
{
    pc_ctr c;
    vs_menu_containerData* t;
    reset();
    for (int i = 0; i < 7; ++i)
        bag_indices[i] = (u_char*[]){ bag_idx.weapons, bag_idx.blades, bag_idx.grips, bag_idx.shields, bag_idx.armor,
            bag_idx.gems, bag_idx.misc }[i];
    bag.misc[3].id = 330, bag.misc[3].count = 12, bag.misc[3].index = 4;
    bag_idx.misc[0] = 4;
    bag.armor[15].id = 9, bag_idx.armor[0] = 16;
    c = ctx(0);
    pc_ctr_bag_to_container(&c);
    CHECK(st->gadgetBag.data.misc[3].count == 12 && st->gadgetBag.indices.misc[0] == 4 && st->gadgetBag.data.armor[15].id == 9
              && st->gadgetBag.indices.armor[0] == 16,
        "the bag widened (1/4 of each array, the u_char lists to u_short)");
    st->gadgetBag.data.misc[5].id = 331, st->gadgetBag.data.misc[5].count = 1;
    pc_ctr_container_to_bag(&c);
    CHECK(bag.misc[5].id == 331 && bag_idx.misc[1] == 6 && bag_idx.misc[0] == 4, "back: defragmented, truncated (%d %d)",
        bag_idx.misc[0], bag_idx.misc[1]);

    /* the bag's narrow references become the container's wide ones and return as they were */
    reset();
    for (int i = 0; i < 7; ++i)
        bag_indices[i] = (u_char*[]){ bag_idx.weapons, bag_idx.blades, bag_idx.grips, bag_idx.shields, bag_idx.armor,
            bag_idx.gems, bag_idx.misc }[i];
    bag.weapons[5].index = 6, bag.weapons[5].blade = 14, bag.weapons[5].grip = 9, bag.weapons[5].gems[0] = 40,
    bag.weapons[5].gems[1] = 41, bag.weapons[5].gems[3] = 0x77, bag.weapons[5].isEquipped = 1;
    bag.blades[13].id = 4, bag.blades[13].assembledWeaponIndex = 6;
    bag.grips[8].id = 41, bag.grips[8].assembledWeaponIndex = 6;
    bag.gems[39].id = 270, bag.gems[39].setItemIndex = 6;
    bag.gems[40].id = 271, bag.gems[40].setItemIndex = 6;
    bag.shields[7].base.id = 6, bag.shields[7].gems[0] = 48;
    bag.gems[47].id = 272, bag.gems[47].setItemIndex = 0x80 | 8;
    bag_idx.weapons[0] = 6, bag_idx.shields[0] = 8;
    {
        static vs_main_inventory_t before;
        memcpy(&before, &bag, sizeof bag);
        c = ctx(0);
        pc_ctr_bag_to_container(&c);
        t = &st->gadgetBag.data;
        CHECK(t->weaponBlade[5] == 14 && t->weaponGrip[5] == 9 && t->weaponGems[5][0] == 40 && t->weaponGems[5][1] == 41
                && t->bladeWeapon[13] == 6 && t->gripWeapon[8] == 6 && t->gemSet[39] == 6 && t->shieldGems[7][0] == 48
                && t->gemSet[47] == (8 | VS_CTR_SET_SHIELD) && t->weapons[5].gems[3] == 0x77 && narrow_clean(t),
            "the bag's references widened (the shield flag moved to bit 15), the records' bytes clear");
        pc_ctr_container_to_bag(&c);
        CHECK(!memcmp(&before, &bag, sizeof bag), "and narrowed back: the bag as it was");
    }
}


/* ---- the capacity setting and the resident store ---- */

static void test_capacity(void)
{
    int c;

    pc_container_capacity = PC_CTR_CAP_DEFAULT;
    for (c = 0; c < 7; ++c) {
        CHECK(pc_ctr_cap(c) == 999, "the container holds 999 of category %d (%d)", c, pc_ctr_cap(c));
        CHECK(pc_ctr_slots(c) == 999, "the working container's extent %d (%d)", c, pc_ctr_slots(c));
    }
    CHECK(pc_ctr_cap(7) == 2 && pc_ctr_slots(7) == 2, "the Manage entry has 2");
    pc_container_capacity = 10;
    for (c = 0; c < 7; ++c)
        CHECK(pc_ctr_cap(c) == 10 && pc_ctr_slots(c) == 999, "setting 10: category %d", c);
    pc_container_capacity = 5000;
    CHECK(pc_ctr_cap(6) == 999, "above 999 clamps");
    pc_container_capacity = 0;
    CHECK(pc_ctr_cap(6) == 1, "below 1 clamps");
    pc_container_capacity = PC_CTR_CAP_DEFAULT;

    /* a lowered setting stops adding but never hides what is there: 20 gems, setting 5 */
    reset();
    for (c = 0; c < 20; ++c) {
        st->container.data.gems[c].id = 270;
        st->container.data.gems[c].index = c + 1;
    }
    pc_container_capacity = 5;
    CHECK(pc_ctr_count(5, &st->container.data) == 20, "counts see every record whatever the setting");
    {
        static vs_menu_containerData src;
        memset(&src, 0, sizeof src);
        src.gems[0].id = 271;
        CHECK(pc_ctr_copy_item(PC_CTR_COPY | 5, &st->container.data, 0, &src) == 0, "full at or above the limit: no room");
    }
    pc_container_capacity = PC_CTR_CAP_DEFAULT;
}

static pc_store_item blank(void)
{
    pc_store_item it;
    memset(&it, 0, sizeof it);
    return it;
}

/* a store of n of everything: weapon i has blade i, grip i, gem i; shield i has gem n-1-i; a loose armor, a misc */
static void fill(pc_store* s, int n)
{
    pc_store_clear(s);
    for (int i = 0; i < n; ++i) {
        pc_store_item w = blank(), b = blank(), g = blank(), sh = blank(), a = blank(), gm = blank(), m = blank();
        vs_main_inventoryWeapon* wr = (void*)w.rec;
        vs_main_inventoryBlade* br = (void*)b.rec;
        vs_main_inventoryGrip* gr = (void*)g.rec;
        vs_main_inventoryShield* sr = (void*)sh.rec;
        vs_main_inventoryArmor* ar = (void*)a.rec;
        vs_main_inventoryGem* gmr = (void*)gm.rec;
        vs_main_inventoryMisc* mr = (void*)m.rec;
        wr->name[0] = 'A' + i % 26;
        wr->name[1] = i & 0x7F;
        w.ref[0] = i + 1, w.ref[1] = i + 1, w.ref[2] = i + 1;
        br->id = 1 + i % 200, b.parent = i + 1;
        gr->id = 1 + i % 100, gr->gemSlots = 1, g.parent = i + 1;
        sr->base.id = 1 + i % 50, sh.ref[0] = n - i;
        ar->id = 1 + i % 90;
        gmr->id = 270 + i % 20;
        if (i < n / 2)
            gm.parent = i + 1; /* set in weapon i */
        else
            gm.parent = n - i, gm.parent_shield = 1; /* set in shield n-i (the shield that holds it) */
        mr->id = 300 + i % 60, mr->count = 1 + i % 100;
        CHECK(pc_store_push(s, 0, &w) == i + 1 && pc_store_push(s, 1, &b) == i + 1 && pc_store_push(s, 2, &g) == i + 1
                && pc_store_push(s, 3, &sh) == i + 1 && pc_store_push(s, 4, &a) == i + 1
                && pc_store_push(s, 5, &gm) == i + 1 && pc_store_push(s, 6, &m) == i + 1,
            "push %d", i);
    }
}

static int same_store(const pc_store* a, const pc_store* b)
{
    for (int c = 0; c < 7; ++c) {
        if (a->count[c] != b->count[c])
            return 0;
        for (int i = 0; i < a->count[c]; ++i)
            if (memcmp(&a->item[c][i], &b->item[c][i], sizeof(pc_store_item)))
                return 0;
    }
    return 1;
}

static void test_store(void)
{
    static pc_store s, t;
    static vs_menu_containerData d;
    static vs_menu_containerIndices x;
    unsigned char* buf;
    size_t n;
    unsigned long long digest = 0;

    /* 999 of everything, references past 127 and 255 */
    fill(&s, 999);
    CHECK(pc_store_count(&s, 5) == 999 && pc_store_at(&s, 0, 998)->ref[0] == 999, "999 per category with wide refs");
    CHECK(pc_store_push(&s, 6, pc_store_at(&s, 6, 0)) == 0, "the 1000th is refused");
    n = pc_store_serialize(&s, 0xABCDEF0123456789ULL, NULL, 0);
    buf = malloc(n);
    CHECK(pc_store_serialize(&s, 0xABCDEF0123456789ULL, buf, n) == n, "serialize");
    memset(&t, 0, sizeof t);
    CHECK(pc_store_deserialize(&t, buf, n, &digest) == 0 && digest == 0xABCDEF0123456789ULL && same_store(&s, &t),
        "round trip through the native format");
    CHECK(pc_store_deserialize(&t, buf, n - 1, NULL) == -1, "truncated");
    buf[4] = 9;
    CHECK(pc_store_deserialize(&t, buf, n, NULL) == -2, "unknown version");
    buf[4] = 1, buf[16 + 4 * 1] = 0xFF, buf[16 + 4 * 1 + 1] = 0xFF;
    CHECK(pc_store_deserialize(&t, buf, n, NULL) == -3, "count past 999");
    buf[16 + 4 * 1] = 999 & 0xFF, buf[16 + 4 * 1 + 1] = 999 >> 8;
    memset(buf + 8 + 4 + 4 + 28 + 64 + 8, 0x7F, 4); /* weapon 0's blade ref: past the blades */
    CHECK(pc_store_deserialize(&t, buf, n, NULL) == -3, "a reference past its array is refused");
    free(buf);

    /* a card section takes what fits and drops what belongs with what does not */
    {
        static vs_menu_cardContainer card;
        int left = pc_store_to_card(&s, &card), weapons = 0, gems = 0, misc = 0;
        for (int i = 0; i < 32; ++i)
            weapons += card.weapons[i].blade != 0;
        for (int i = 0; i < 192; ++i)
            gems += card.gems[i].id != 0;
        for (int i = 0; i < 256; ++i)
            misc += card.misc[i].id != 0;
        CHECK(left > 0, "the card section reports what was left out (%d)", left);
        CHECK(weapons <= 32 && gems <= 192 && misc == 256, "card counts %d %d %d", weapons, gems, misc);
        for (int w = 0; w < 32; ++w) {
            if (!card.weapons[w].blade)
                continue;
            CHECK(card.weapons[w].index == w + 1 && card.blades[card.weapons[w].blade - 1].assembledWeaponIndex == w + 1
                    && card.grips[card.weapons[w].grip - 1].assembledWeaponIndex == w + 1
                    && card.gems[card.weapons[w].gems[0] - 1].setItemIndex == w + 1 && card.weapons[w].gems[1] == 0,
                "card weapon %d keeps its parts", w);
        }
    }

    /* 999 of everything through a working container and back: the store as it was, references past a byte included */
    {
        pc_store_to_work(&s, &d, &x);
        CHECK(d.weaponBlade[998] == 999 && d.weaponGrip[998] == 999 && d.weaponGems[998][0] == 999 && d.shieldGems[0][0] == 999
                && x.misc[998] == 999 && x.weapons[0] == 1 && pc_ctr_count(5, &d) == 999 && pc_ctr_count(6, &d) == 999,
            "999 in the working container, wide references");
        CHECK(narrow_clean(&d), "the working container's records carry no narrow reference");
        memset(&t, 0, sizeof t);
        pc_store_from_work(&t, &d, &x);
        CHECK(same_store(&s, &t), "the working container's round trip: the store unchanged");
        /* a reordered list: the store follows the display order, references renumbered */
        for (int i = 0; i < 999 / 2; ++i) {
            u_short tmp = x.blades[i];
            x.blades[i] = x.blades[998 - i];
            x.blades[998 - i] = tmp;
        }
        pc_store_from_work(&t, &d, &x);
        CHECK(pc_store_at(&t, 0, 0)->ref[0] == 999 && pc_store_at(&t, 0, 998)->ref[0] == 1
                && pc_store_at(&t, 1, 0)->parent == 999 && pc_store_at(&t, 1, 998)->parent == 1,
            "reversed blade order: the weapons follow their blades");
    }

    /* the working container -> the store -> the working container, unchanged (indices NULL: slot order) */
    reset();
    {
        vs_menu_container* k = &st->container;
        weapon(k, 0, 3, 5, 7, 9, 2);
        weapon(k, 1, 0, 1, 2, 0, 1);
        k->data.shields[0].base.id = 6;
        k->data.shields[0].index = 1;
        k->data.shieldGems[0][0] = 12;
        k->data.gems[11].id = 272;
        k->data.gemSet[11] = 1 | VS_CTR_SET_SHIELD; /* set in shield 1 */
        k->data.gems[11].index = 12;
        k->data.armor[0].id = 4, k->data.armor[0].index = 1;
        misc(k, 0, 330, 12);
        misc(k, 1, 331, 100);
        for (int i = 0; i < 7; ++i)
            pc_ctr_defragment(i, k);
        memset(&t, 0, sizeof t);
        pc_store_from_work(&t, &k->data, &k->indices);
        CHECK(pc_store_count(&t, 0) == 2 && pc_store_count(&t, 1) == 2 && pc_store_count(&t, 5) == 4
                && pc_store_count(&t, 3) == 1 && pc_store_count(&t, 6) == 2,
            "imported counts %d %d %d", pc_store_count(&t, 0), pc_store_count(&t, 1), pc_store_count(&t, 5));
        pc_store_to_work(&t, &d, &x);
        /* the container was built in slots out of order, so compare through the references: weapon 0 is the one with 2 gems */
        {
            vs_main_inventoryWeapon* w0 = &d.weapons[0];
            CHECK(w0->index == 1 && d.bladeWeapon[d.weaponBlade[0] - 1] == 1 && d.weaponGems[0][0] != 0
                    && d.gemSet[d.weaponGems[0][0] - 1] == 1 && d.weaponGems[0][2] == 0 && !memcmp(w0->name, "Sword", 6),
                "weapon 0 round trip");
            CHECK(d.shieldGems[0][0] != 0 && d.gemSet[d.shieldGems[0][0] - 1] == (VS_CTR_SET_SHIELD | 1),
                "the shield's gem keeps its link");
            CHECK(d.misc[0].count == 12 && d.misc[1].count == 100 && x.misc[0] == 1 && x.misc[1] == 2, "misc packed");
        }
        /* an already compact container survives byte for byte */
        {
            static vs_menu_containerData e;
            memcpy(&e, &d, sizeof e);
            pc_store_from_work(&t, &e, NULL);
            memset(&d, 0, sizeof d);
            pc_store_to_work(&t, &d, &x);
            CHECK(!memcmp(&d, &e, sizeof d), "a packed container is unchanged");
        }
    }

    /* gems[3] (the QoL weapon slots' byte) is carried, never taken for a gem */
    {
        static vs_menu_containerData e;
        memset(&e, 0, sizeof e);
        e.weaponBlade[0] = 1, e.weaponGrip[0] = 1, e.weapons[0].gems[3] = 0xA5, e.weapons[0].index = 1;
        e.blades[0].id = 3, e.bladeWeapon[0] = 1, e.blades[0].index = 1;
        e.grips[0].id = 40, e.gripWeapon[0] = 1, e.grips[0].index = 1;
        pc_store_from_work(&t, &e, NULL);
        memset(&d, 0, sizeof d);
        pc_store_to_work(&t, &d, &x);
        CHECK(d.weapons[0].gems[3] == 0xA5 && !memcmp(&d, &e, sizeof d), "gems[3] kept");
    }

    /* remove renumbers: blade 2 of 3 removed, the weapons' refs shift, the one that had it loses it */
    fill(&s, 3);
    pc_store_remove(&s, 1, 1);
    CHECK(pc_store_count(&s, 1) == 2 && pc_store_at(&s, 0, 0)->ref[0] == 1 && pc_store_at(&s, 0, 1)->ref[0] == 0
            && pc_store_at(&s, 0, 2)->ref[0] == 2,
        "remove renumbers references (%d %d %d)", pc_store_at(&s, 0, 0)->ref[0], pc_store_at(&s, 0, 1)->ref[0],
        pc_store_at(&s, 0, 2)->ref[0]);
    pc_store_reset(&s);
    pc_store_reset(&t);
}

/* what a save does with the store (container_resident.c pc_resident_save_fill / pc_resident_saved): the card's section, then the sidecar
 * written against it; returns how many items the section leaves out */
static int save_for_card(const pc_store* s, void* card, const char* sidecar_path)
{
    int out = pc_store_to_card(s, card);

    if (sidecar_path)
        pc_store_write_sidecar(s, pc_store_digest(card), sidecar_path);
    return out;
}

/* a save's container: the card section and the sidecar */
static void test_card(void)
{
    static pc_store s, t;
    static vs_menu_cardContainer card, card2;
    const char* path = "container_store_probe.sidecar";
    FILE* f;

    remove(path);
    /* an old card save's container (within the old limits): no sidecar, so it imports, and saving it back is unchanged */
    memset(&card, 0, sizeof card);
    card.weapons[0].blade = 1, card.weapons[0].grip = 1, card.weapons[0].gems[0] = 1, card.weapons[0].index = 1;
    card.blades[0].id = 3, card.blades[0].assembledWeaponIndex = 1, card.blades[0].index = 1;
    card.grips[0].id = 40, card.grips[0].assembledWeaponIndex = 1, card.grips[0].index = 1, card.grips[0].gemSlots = 1;
    card.gems[0].id = 270, card.gems[0].setItemIndex = 1, card.gems[0].index = 1;
    card.misc[0].id = 330, card.misc[0].count = 99, card.misc[0].index = 1;
    CHECK(pc_store_load_for_card(&s, &card, path) == 0 && pc_store_count(&s, 0) == 1 && pc_store_count(&s, 6) == 1,
        "an old card's container imports");
    memset(&card2, 0, sizeof card2);
    CHECK(save_for_card(&s, &card2, NULL) == 0 && !memcmp(&card, &card2, sizeof card), "and saves back unchanged");

    /* over the old limits: 400 gems, 999 misc, 300 weapons; the card has the window, the sidecar all */
    fill(&s, 999);
    memset(&card, 0, sizeof card);
    CHECK(save_for_card(&s, &card, path) > 0, "the card gets a window");
    memset(&t, 0, sizeof t);
    CHECK(pc_store_load_for_card(&t, &card, path) == 1 && same_store(&s, &t), "reloaded from the sidecar: all 999");
    /* another build or an emulator changed the card: the card wins */
    card.misc[0].count ^= 1;
    CHECK(pc_store_load_for_card(&t, &card, path) == 0 && pc_store_count(&t, 6) == 256 && pc_store_count(&t, 5) <= 192,
        "a changed card imports (the sidecar is stale)");
    card.misc[0].count ^= 1;
    CHECK(pc_store_load_for_card(&t, &card, path) == 1, "restored: the sidecar again");
    f = fopen(path, "r+b");
    if (f) {
        fseek(f, 4, SEEK_SET);
        fputc(7, f); /* a version this build does not know */
        fclose(f);
    }
    CHECK(pc_store_load_for_card(&t, &card, path) == 0 && pc_store_count(&t, 6) == 256, "an unknown version imports");
    remove(path);
    CHECK(pc_store_load_for_card(&t, &card, path) == 0, "no sidecar imports");
    pc_store_reset(&s);
    pc_store_reset(&t);
}


/* ---- the bag <-> store move ---- */

static void order_all(void) /* the bag's display order: every occupied slot, in slot order */
{
    static const int ids[7] = { 0, 1, 2, 3, 4, 5, 6 };
    u_char* lists[7] = { bag_idx.weapons, bag_idx.blades, bag_idx.grips, bag_idx.shields, bag_idx.armor, bag_idx.gems,
        bag_idx.misc };
    pc_bag b = { &bag, &bag_idx };
    memset(&bag_idx, 0, sizeof bag_idx);
    for (int c = 0; c < 7; ++c) {
        int n = 0;
        (void)ids;
        for (int i = 0; i < bag_caps[c]; ++i) {
            int id = c == 0 ? bag.weapons[i].blade : c == 1 ? bag.blades[i].id : c == 2 ? bag.grips[i].id
                : c == 3 ? bag.shields[i].base.id : c == 4 ? bag.armor[i].id : c == 5 ? bag.gems[i].id : bag.misc[i].id;
            if (id)
                lists[c][n++] = i + 1;
        }
    }
    (void)b;
}

static int in_order(const u_char* list, int cap, int slot)
{
    for (int i = 0; i < cap; ++i)
        if (list[i] == slot + 1)
            return 1;
    return 0;
}

/* a bag with: weapon 2 (blade 5, grip 3 with 2 gem slots, gems 10 and 11, the QoL byte set), the equipped weapon 0
 * (blade 0, grip 0), shield 1 with gem 12, armor 3 and the equipped armor 4, a loose blade 9 and gem 20, misc 330 x60
 * and 331 x100 */
static void move_bag(void)
{
    memset(&bag, 0, sizeof bag);
    bag.weapons[2].index = 3, bag.weapons[2].blade = 6, bag.weapons[2].grip = 4, bag.weapons[2].gems[0] = 11,
    bag.weapons[2].gems[1] = 12, bag.weapons[2].gems[3] = 0xA5;
    memcpy(bag.weapons[2].name, "Sword", 6);
    bag.blades[5].id = 7, bag.blades[5].assembledWeaponIndex = 3, bag.blades[5].index = 6;
    bag.grips[3].id = 40, bag.grips[3].gemSlots = 2, bag.grips[3].assembledWeaponIndex = 3, bag.grips[3].index = 4;
    bag.gems[10].id = 270, bag.gems[10].setItemIndex = 3, bag.gems[10].index = 11;
    bag.gems[11].id = 271, bag.gems[11].setItemIndex = 3, bag.gems[11].index = 12;
    bag.weapons[0].index = 1, bag.weapons[0].blade = 1, bag.weapons[0].grip = 1, bag.weapons[0].isEquipped = 1;
    bag.blades[0].id = 1, bag.blades[0].assembledWeaponIndex = 1, bag.blades[0].index = 1;
    bag.grips[0].id = 2, bag.grips[0].assembledWeaponIndex = 1, bag.grips[0].index = 1;
    bag.shields[1].index = 2, bag.shields[1].base.id = 6, bag.shields[1].gems[0] = 13;
    bag.gems[12].id = 272, bag.gems[12].setItemIndex = 0x80 | 2, bag.gems[12].index = 13;
    bag.armor[3].id = 9, bag.armor[3].index = 4;
    bag.armor[4].id = 10, bag.armor[4].limb = 1, bag.armor[4].index = 5;
    bag.blades[9].id = 11, bag.blades[9].index = 10;
    bag.gems[20].id = 273, bag.gems[20].index = 21;
    bag.misc[0].id = 330, bag.misc[0].count = 60, bag.misc[0].index = 1;
    bag.misc[1].id = 331, bag.misc[1].count = 100, bag.misc[1].index = 2;
    order_all();
}

static int store_misc_push(pc_store* s, int id, int count)
{
    pc_store_item it = blank();
    ((vs_main_inventoryMisc*)it.rec)->id = id;
    ((vs_main_inventoryMisc*)it.rec)->count = count;
    return pc_store_push(s, 6, &it);
}

/* a store holding one weapon with a blade, a grip and `gems` gems */
static void store_weapon(pc_store* s, int gems)
{
    pc_store_item w = blank(), b = blank(), g = blank();
    pc_store_clear(s);
    ((vs_main_inventoryBlade*)b.rec)->id = 7, b.parent = 1;
    ((vs_main_inventoryGrip*)g.rec)->id = 40, ((vs_main_inventoryGrip*)g.rec)->gemSlots = 3, g.parent = 1;
    memcpy(((vs_main_inventoryWeapon*)w.rec)->name, "Axe", 4);
    w.ref[0] = pc_store_push(s, 1, &b);
    w.ref[1] = pc_store_push(s, 2, &g);
    for (int i = 0; i < gems; ++i) {
        pc_store_item gm = blank();
        ((vs_main_inventoryGem*)gm.rec)->id = 270 + i, gm.parent = 1;
        w.ref[2 + i] = pc_store_push(s, 5, &gm);
    }
    pc_store_push(s, 0, &w);
}

static void test_move(void)
{
    static pc_store s, before, big;
    static vs_main_inventory_t bag_before;
    static vs_main_inventoryIndices_t idx_before;
    pc_bag b = { &bag, &bag_idx };
    int moved = -1;

    move_bag();
    pc_store_clear(&s);

    /* refusals change nothing */
    memcpy(&bag_before, &bag, sizeof bag), memcpy(&idx_before, &bag_idx, sizeof bag_idx);
    pc_store_copy(&before, &s);
    CHECK(pc_move_to_store(&s, &b, 0, 0, 0, &moved) == PC_MOVE_EQUIPPED && moved == 0, "the equipped weapon stays");
    CHECK(pc_move_to_store(&s, &b, 4, 4, 0, NULL) == PC_MOVE_EQUIPPED, "the equipped armor stays");
    CHECK(pc_move_to_store(&s, &b, 1, 0, 0, NULL) == PC_MOVE_ASSEMBLED, "a blade of the equipped weapon is not loose");
    CHECK(pc_move_to_store(&s, &b, 5, 12, 0, NULL) == PC_MOVE_ASSEMBLED, "a gem set in a shield is not loose");
    CHECK(pc_move_to_store(&s, &b, 0, 1, 0, NULL) == PC_MOVE_NO_ITEM, "an empty slot");
    CHECK(pc_move_to_store(&s, &b, 7, 0, 0, NULL) == PC_MOVE_NO_ITEM && pc_move_to_store(&s, &b, -1, 0, 0, NULL) == PC_MOVE_NO_ITEM,
        "the Manage entry is not a category");

    CHECK(!memcmp(&bag, &bag_before, sizeof bag) && !memcmp(&bag_idx, &idx_before, sizeof bag_idx) && same_store(&s, &before),
        "refused: bag and store as they were");
    bag.misc[5].id = PC_CTR_FIRST_KEY, bag.misc[5].count = 1, bag.misc[5].index = 6; /* a key (a sigil is 0x1CA and up) */
    order_all();
    CHECK(pc_move_to_store(&s, &b, 6, 5, 0, NULL) == PC_MOVE_KEY && pc_move_can_store(&s, &b, 6, 5, 1) == PC_MOVE_KEY,
        "a key item is never stored");
    bag.misc[5].id = PC_CTR_FIRST_KEY - 1; /* the last ordinary item is */
    CHECK(pc_move_can_store(&s, &b, 6, 5, 0) == PC_MOVE_OK, "the item before the keys can be");
    bag.misc[5].id = 0;
    order_all();

    /* a weapon with its blade, grip and gems */
    CHECK(pc_move_can_store(&s, &b, 0, 2, 0) == PC_MOVE_OK, "can store");
    CHECK(pc_move_to_store(&s, &b, 0, 2, 0, &moved) == PC_MOVE_OK && moved == 1, "the weapon goes");
    CHECK(pc_store_count(&s, 0) == 1 && pc_store_count(&s, 1) == 1 && pc_store_count(&s, 2) == 1 && pc_store_count(&s, 5) == 2,
        "it brought its parts");
    {
        const pc_store_item* w = pc_store_at(&s, 0, 0);
        const vs_main_inventoryWeapon* wr = (const void*)w->rec;
        CHECK(w->ref[0] == 1 && w->ref[1] == 1 && w->ref[2] == 1 && w->ref[3] == 2 && w->ref[4] == 0, "wide references");
        CHECK(pc_store_at(&s, 1, 0)->parent == 1 && pc_store_at(&s, 2, 0)->parent == 1 && pc_store_at(&s, 5, 1)->parent == 1
                && !pc_store_at(&s, 5, 1)->parent_shield,
            "the parts name their weapon");
        CHECK(wr->blade == 0 && wr->gems[0] == 0 && wr->gems[3] == 0xA5 && !memcmp(wr->name, "Sword", 6),
            "the record: narrow references cleared, the QoL byte and the name kept");
    }
    CHECK(bag.weapons[2].blade == 0 && bag.blades[5].id == 0 && bag.grips[3].id == 0 && bag.gems[10].id == 0 && bag.gems[11].id == 0,
        "the bag let go of all of it");
    CHECK(!in_order(bag_idx.weapons, 8, 2) && !in_order(bag_idx.blades, 16, 5) && !in_order(bag_idx.gems, 48, 10)
            && in_order(bag_idx.weapons, 8, 0) && in_order(bag_idx.gems, 48, 12) && in_order(bag_idx.gems, 48, 20),
        "the display order dropped them and kept the rest");
    CHECK(bag.weapons[2].index == 3, "an emptied record keeps its own index");

    /* a shield with its gem, armor, loose blade and gem */
    CHECK(pc_move_to_store(&s, &b, 3, 1, 0, NULL) == PC_MOVE_OK && pc_store_count(&s, 3) == 1 && pc_store_count(&s, 5) == 3
            && pc_store_at(&s, 5, 2)->parent_shield && pc_store_at(&s, 5, 2)->parent == 1 && pc_store_at(&s, 3, 0)->ref[0] == 3,
        "a shield with its gem");
    CHECK(pc_move_to_store(&s, &b, 4, 3, 0, NULL) == PC_MOVE_OK && pc_move_to_store(&s, &b, 1, 9, 0, NULL) == PC_MOVE_OK
            && pc_move_to_store(&s, &b, 5, 20, 0, NULL) == PC_MOVE_OK && pc_store_count(&s, 4) == 1 && pc_store_count(&s, 1) == 2
            && pc_store_count(&s, 5) == 4,
        "armor, a loose blade, a loose gem");

    /* misc: poured into a stack with room, the rest new; part of a stack */
    store_misc_push(&s, 330, 70);
    CHECK(pc_move_to_store(&s, &b, 6, 0, 0, &moved) == PC_MOVE_OK && moved == 60 && bag.misc[0].id == 0
            && pc_store_count(&s, 6) == 2 && ((vs_main_inventoryMisc*)pc_store_at(&s, 6, 0)->rec)->count == 100
            && ((vs_main_inventoryMisc*)pc_store_at(&s, 6, 1)->rec)->count == 30,
        "60 of 330 into a stack of 70: 100 and a new 30 (%d)", pc_store_count(&s, 6));
    CHECK(pc_move_to_store(&s, &b, 6, 1, 25, &moved) == PC_MOVE_OK && moved == 25 && bag.misc[1].count == 75
            && pc_store_count(&s, 6) == 3 && ((vs_main_inventoryMisc*)pc_store_at(&s, 6, 2)->rec)->count == 25
            && in_order(bag_idx.misc, 64, 1),
        "25 of a 100 stack");
    CHECK(pc_move_to_store(&s, &b, 6, 1, 500, &moved) == PC_MOVE_OK && moved == 75 && bag.misc[1].id == 0
            && ((vs_main_inventoryMisc*)pc_store_at(&s, 6, 2)->rec)->count == 100,
        "more than it has: all of it");

    /* back: the weapon returns to the bag whole, at the lowest empty slot, with the bag's own references */
    memcpy(&before, &s, sizeof s);
    CHECK(pc_move_to_bag(&s, &b, 1, 0, 0, NULL) == PC_MOVE_ASSEMBLED, "a store blade that is a weapon's part stays put");
    CHECK(pc_move_to_bag(&s, &b, 0, 3, 0, NULL) == PC_MOVE_NO_ITEM, "no such store item");
    CHECK(pc_move_to_bag(&s, &b, 0, 0, 0, &moved) == PC_MOVE_OK && moved == 1, "the weapon comes out");
    {
        const vs_main_inventoryWeapon* w = &bag.weapons[1];
        CHECK(w->index == 2 && w->blade && w->grip && w->gems[0] && w->gems[1] && !w->gems[2] && w->gems[3] == 0xA5
                && !memcmp(w->name, "Sword", 6),
            "the weapon's record and the QoL byte");
        CHECK(bag.blades[w->blade - 1].id == 7 && bag.blades[w->blade - 1].assembledWeaponIndex == 2
                && bag.grips[w->grip - 1].id == 40 && bag.grips[w->grip - 1].assembledWeaponIndex == 2
                && bag.gems[w->gems[0] - 1].id == 270 && bag.gems[w->gems[0] - 1].setItemIndex == 2
                && bag.gems[w->gems[1] - 1].id == 271 && bag.gems[w->gems[1] - 1].setItemIndex == 2,
            "its parts, named both ways");
        CHECK(in_order(bag_idx.weapons, 8, 1) && in_order(bag_idx.blades, 16, w->blade - 1)
                && in_order(bag_idx.gems, 48, w->gems[1] - 1),
            "and listed");
    }
    CHECK(pc_store_count(&s, 0) == 0 && pc_store_count(&s, 1) == 1 && pc_store_count(&s, 2) == 0 && pc_store_count(&s, 3) == 1
            && pc_store_count(&s, 5) == 2 && pc_store_at(&s, 3, 0)->ref[0] == 1 && pc_store_at(&s, 5, 0)->parent_shield
            && pc_store_at(&s, 5, 0)->parent == 1,
        "the store let go of the weapon and its parts; the shield's gem renumbered");
    /* the shield out too (its gem rides along) and the loose gem is a gem of its own */
    CHECK(pc_move_to_bag(&s, &b, 3, 0, 0, NULL) == PC_MOVE_OK && bag.shields[0].base.id == 6
            && bag.gems[bag.shields[0].gems[0] - 1].id == 272
            && bag.gems[bag.shields[0].gems[0] - 1].setItemIndex == (0x80 | 1) && pc_store_count(&s, 5) == 1
            && ((vs_main_inventoryGem*)pc_store_at(&s, 5, 0)->rec)->id == 273,
        "the shield with its gem; the loose gem is left");

    /* a bag with no room: all or nothing */
    pc_store_copy(&before, &s);
    memcpy(&bag_before, &bag, sizeof bag), memcpy(&idx_before, &bag_idx, sizeof bag_idx);
    for (int i = 0; i < VS_INVENTORY_SHIELDS; ++i)
        if (!bag.shields[i].base.id)
            bag.shields[i].base.id = 1;
    for (int i = 0; i < VS_INVENTORY_GEMS; ++i)
        if (!bag.gems[i].id)
            bag.gems[i].id = 300;
    CHECK(pc_move_to_bag(&s, &b, 5, 0, 0, NULL) == PC_MOVE_FULL, "no room for a gem in the bag");
    memcpy(&bag, &bag_before, sizeof bag);
    memcpy(&bag_idx, &idx_before, sizeof bag_idx);
    /* a weapon needing a gem slot the bag lacks: nothing taken */
    store_weapon(&big, 2);
    memset(&bag, 0, sizeof bag);
    for (int i = 0; i < VS_INVENTORY_GEMS - 1; ++i)
        bag.gems[i].id = 300; /* one gem record free, the weapon brings two */
    order_all();
    memcpy(&bag_before, &bag, sizeof bag), memcpy(&idx_before, &bag_idx, sizeof bag_idx);
    pc_store_copy(&before, &big);
    CHECK(pc_move_to_bag(&big, &b, 0, 0, 0, NULL) == PC_MOVE_FULL, "a weapon whose gems do not fit stays");
    CHECK(!memcmp(&bag, &bag_before, sizeof bag) && !memcmp(&bag_idx, &idx_before, sizeof bag_idx) && same_store(&big, &before),
        "refused: nothing moved");
    bag.gems[VS_INVENTORY_GEMS - 1].id = 300;
    CHECK(pc_move_to_bag(&big, &b, 0, 0, 0, NULL) == PC_MOVE_FULL, "still: the weapon has no free slot at all (gems full)");
    memset(&bag, 0, sizeof bag);
    order_all();
    CHECK(pc_move_to_bag(&big, &b, 0, 0, 0, NULL) == PC_MOVE_OK && pc_store_count(&big, 0) == 0, "with room it comes");

    /* misc from the store into the bag: stacks fill to 100, the rest takes a record */
    memset(&bag, 0, sizeof bag);
    bag.misc[0].id = 330, bag.misc[0].count = 60;
    order_all();
    pc_store_clear(&s);
    store_misc_push(&s, 330, 100);
    CHECK(pc_move_to_bag(&s, &b, 6, 0, 0, &moved) == PC_MOVE_OK && moved == 100 && bag.misc[0].count == 100
            && bag.misc[1].id == 330 && bag.misc[1].count == 60 && pc_store_count(&s, 6) == 0,
        "100 of 330 into a bag stack of 60: 100 and a new 60");
    store_misc_push(&s, 331, 50);
    CHECK(pc_move_to_bag(&s, &b, 6, 0, 20, &moved) == PC_MOVE_OK && moved == 20 && pc_store_count(&s, 6) == 1
            && ((vs_main_inventoryMisc*)pc_store_at(&s, 6, 0)->rec)->count == 30 && bag.misc[2].id == 331 && bag.misc[2].count == 20,
        "20 of a store stack of 50");

    /* the store at 999: references past 127 and 255, and the capacity */
    fill(&big, 999);
    {
        /* a weapon in the bag whose parts all go to the end of full-but-one categories */
        pc_store_remove(&big, 0, 998);
        pc_store_remove(&big, 1, 998);
        pc_store_remove(&big, 2, 998);
        pc_store_remove(&big, 5, 997);
        move_bag();
        pc_store_copy(&before, &big);
        memcpy(&bag_before, &bag, sizeof bag), memcpy(&idx_before, &bag_idx, sizeof bag_idx);
        CHECK(pc_move_can_store(&big, &b, 0, 2, 0) == PC_MOVE_FULL, "999 of gems: the weapon's two gems do not fit in one place");
        CHECK(pc_move_to_store(&big, &b, 0, 2, 0, NULL) == PC_MOVE_FULL && !memcmp(&bag, &bag_before, sizeof bag)
                && same_store(&big, &before),
            "refused at the capacity: nothing moved");
        pc_store_remove(&big, 5, 997);
        CHECK(pc_move_to_store(&big, &b, 0, 2, 0, NULL) == PC_MOVE_OK, "with two gem places left it goes");
        {
            const pc_store_item* w = pc_store_at(&big, 0, 998);
            CHECK(w && w->ref[0] == 999 && w->ref[1] == 999 && w->ref[2] == 998 && w->ref[3] == 999
                    && pc_store_at(&big, 5, 998)->parent == 999,
                "wide references: 998 and 999 (past a byte)");
        }
        CHECK(pc_move_to_store(&big, &b, 3, 1, 0, NULL) == PC_MOVE_FULL, "the shield: its gem has no place");
        CHECK(pc_move_to_store(&big, &b, 4, 3, 0, NULL) == PC_MOVE_FULL, "armor: 999 of it");
        CHECK(pc_move_to_store(&big, &b, 6, 1, 0, NULL) == PC_MOVE_OK, "misc into the 331 stacks with room: no new item needed");
        bag.misc[1].id = 399; /* an item the store has no stack of */
        bag.misc[1].count = 5;
        CHECK(pc_move_to_store(&big, &b, 6, 1, 0, NULL) == PC_MOVE_FULL, "misc with no stack of its kind: 999 stacks, full");
        /* and out again: the weapon from index 998 into an empty bag */
        memset(&bag, 0, sizeof bag);
        order_all();
        CHECK(pc_move_to_bag(&big, &b, 0, 998, 0, NULL) == PC_MOVE_OK && bag.weapons[0].blade && bag.weapons[0].gems[1]
                && pc_store_count(&big, 0) == 998 && pc_store_count(&big, 5) == 997,
            "out of the 999-store again (%d %d)", pc_store_count(&big, 0), pc_store_count(&big, 5));
        /* a lowered capacity setting limits what goes in, never what is there */
        pc_container_capacity = 10;
        memset(&bag, 0, sizeof bag);
        bag.armor[0].id = 5;
        order_all();
        CHECK(pc_move_to_store(&big, &b, 4, 0, 0, NULL) == PC_MOVE_FULL, "capacity 10 under 999 items: full");
        pc_container_capacity = PC_CTR_CAP_DEFAULT;
    }
    pc_store_reset(&s);
    pc_store_reset(&before);
    pc_store_reset(&big);
}

/* --layout: the record layout as JSON (pc/tests/card_fixtures.py with_container builds
 * containers on a card with it: no offsets hard-coded in the test) */
static int layout(void)
{
#define OFF(t, f) (int)offsetof(t, f)
    /* "container" / "arrays": the card's section (vs_menu_cardContainer); "work": the container the menus work in */
    printf("{\"container\":%d,\"arrays\":{\"weapons\":%d,\"shields\":%d,\"blades\":%d,\"grips\":%d,"
           "\"armor\":%d,\"gems\":%d,\"misc\":%d},",
        (int)sizeof(vs_menu_cardContainer), OFF(vs_menu_cardContainer, weapons), OFF(vs_menu_cardContainer, shields),
        OFF(vs_menu_cardContainer, blades), OFF(vs_menu_cardContainer, grips), OFF(vs_menu_cardContainer, armor),
        OFF(vs_menu_cardContainer, gems), OFF(vs_menu_cardContainer, misc));
    printf("\"work\":{\"size\":%d,\"slots\":%d,\"indices\":%d,\"arrays\":{\"weapons\":%d,\"shields\":%d,\"blades\":%d,"
           "\"grips\":%d,\"armor\":%d,\"gems\":%d,\"misc\":%d},\"refs\":{\"weaponBlade\":%d,\"weaponGrip\":%d,"
           "\"weaponGems\":%d,\"shieldGems\":%d,\"bladeWeapon\":%d,\"gripWeapon\":%d,\"gemSet\":%d},"
           "\"storage\":{\"size\":%d,\"storedContainer\":%d,\"transferPreview\":%d,\"stagedTransfer\":%d,\"itemsToTransfer\":%d,\"container\":%d,"
           "\"gadgetBag\":%d}},",
        (int)sizeof(vs_menu_containerData), VS_MENU_CONTAINER_SLOTS, (int)sizeof(vs_menu_containerIndices),
        OFF(vs_menu_containerData, weapons), OFF(vs_menu_containerData, shields), OFF(vs_menu_containerData, blades),
        OFF(vs_menu_containerData, grips), OFF(vs_menu_containerData, armor), OFF(vs_menu_containerData, gems),
        OFF(vs_menu_containerData, misc), OFF(vs_menu_containerData, weaponBlade), OFF(vs_menu_containerData, weaponGrip),
        OFF(vs_menu_containerData, weaponGems), OFF(vs_menu_containerData, shieldGems), OFF(vs_menu_containerData, bladeWeapon),
        OFF(vs_menu_containerData, gripWeapon), OFF(vs_menu_containerData, gemSet), (int)sizeof(vs_menu_inventoryStorage_t),
        OFF(vs_menu_inventoryStorage_t, storedContainer), OFF(vs_menu_inventoryStorage_t, transferPreview), OFF(vs_menu_inventoryStorage_t, stagedTransfer),
        OFF(vs_menu_inventoryStorage_t, itemsToTransfer), OFF(vs_menu_inventoryStorage_t, container),
        OFF(vs_menu_inventoryStorage_t, gadgetBag));
    printf("\"sizes\":{\"weapons\":%d,\"shields\":%d,\"blades\":%d,\"grips\":%d,\"armor\":%d,\"gems\":%d,"
           "\"misc\":%d},",
        (int)sizeof(vs_main_inventoryWeapon), (int)sizeof(vs_main_inventoryShield), (int)sizeof(vs_main_inventoryBlade),
        (int)sizeof(vs_main_inventoryGrip), (int)sizeof(vs_main_inventoryArmor), (int)sizeof(vs_main_inventoryGem),
        (int)sizeof(vs_main_inventoryMisc));
    printf("\"bag\":{\"size\":%d,\"weapons\":%d,\"shields\":%d,\"blades\":%d,\"grips\":%d,\"armor\":%d,"
           "\"gems\":%d,\"misc\":%d,\"indices\":%d},",
        (int)sizeof(vs_main_inventory_t), OFF(vs_main_inventory_t, weapons), OFF(vs_main_inventory_t, shields),
        OFF(vs_main_inventory_t, blades), OFF(vs_main_inventory_t, grips), OFF(vs_main_inventory_t, armor),
        OFF(vs_main_inventory_t, gems), OFF(vs_main_inventory_t, misc), (int)sizeof(vs_main_inventoryIndices_t));
    printf("\"fields\":{\"weapon_index\":%d,\"weapon_blade\":%d,\"weapon_grip\":%d,\"weapon_equipped\":%d,"
           "\"weapon_gems\":%d,\"blade_parent\":%d,\"blade_index\":%d,\"grip_slots\":%d,\"grip_parent\":%d,"
           "\"grip_index\":%d,\"shield_index\":%d,\"shield_equipped\":%d,\"shield_slots\":%d,\"shield_gems\":%d,"
           "\"armor_limb\":%d,\"armor_index\":%d,\"gem_id\":%d,\"gem_parent\":%d,\"gem_index\":%d,"
           "\"gem_str\":%d,\"misc_id\":%d,\"misc_count\":%d,\"misc_index\":%d}}\n",
        OFF(vs_main_inventoryWeapon, index), OFF(vs_main_inventoryWeapon, blade), OFF(vs_main_inventoryWeapon, grip),
        OFF(vs_main_inventoryWeapon, isEquipped), OFF(vs_main_inventoryWeapon, gems), OFF(vs_main_inventoryBlade,
                                                                                         assembledWeaponIndex),
        OFF(vs_main_inventoryBlade, index), OFF(vs_main_inventoryGrip, gemSlots),
        OFF(vs_main_inventoryGrip, assembledWeaponIndex), OFF(vs_main_inventoryGrip, index),
        OFF(vs_main_inventoryShield, index), OFF(vs_main_inventoryShield, isEquipped),
        OFF(vs_main_inventoryShield, base) + OFF(vs_main_inventoryArmor, gemSlots), OFF(vs_main_inventoryShield, gems),
        OFF(vs_main_inventoryArmor, limb), OFF(vs_main_inventoryArmor, index), OFF(vs_main_inventoryGem, id),
        OFF(vs_main_inventoryGem, setItemIndex), OFF(vs_main_inventoryGem, index), OFF(vs_main_inventoryGem, strength),
        OFF(vs_main_inventoryMisc, id), OFF(vs_main_inventoryMisc, count), OFF(vs_main_inventoryMisc, index));
#undef OFF
    return 0;
}

/* --import FILE: a container section as a card save holds it (0x3C00 decoded bytes, pc/tests/container_import_check.py):
 * imported into the store and written back as a card image gets it must be unchanged. Prints the counts. */
static int import_check(const char* path)
{
    static pc_store s;
    static unsigned char in[sizeof(vs_menu_cardContainer)], out[sizeof(vs_menu_cardContainer)];
    FILE* f = fopen(path, "rb");
    int left;

    if (!f || fread(in, 1, sizeof in, f) != sizeof in) {
        fprintf(stderr, "import: cannot read %s\n", path);
        return 2;
    }
    fclose(f);
    pc_store_from_card(&s, in);
    left = pc_store_to_card(&s, out);
    printf("{\"counts\":[%d,%d,%d,%d,%d,%d,%d],\"left_out\":%d,\"unchanged\":%s}\n", s.count[0], s.count[1], s.count[2],
        s.count[3], s.count[4], s.count[5], s.count[6], left, !memcmp(in, out, sizeof in) ? "true" : "false");
    return left == 0 && !memcmp(in, out, sizeof in) ? 0 : 1;
}

/* --work CARD OUT: a card's container section (0x3C00 decoded bytes) as the game puts it into the working container's data
 * (the storedContainer the container menu starts from), written to OUT; --card-from-work WORK OUT: a working container (its data, then its
 * display order) as the card section the save carries. For pc/tests/ui_container_smoke.py to compare the game's RAM with. */
static int convert(const char* mode, const char* in_path, const char* out_path)
{
    static pc_store s;
    static unsigned char in[sizeof(vs_menu_containerData) + sizeof(vs_menu_containerIndices)];
    static vs_menu_containerData work;
    static vs_menu_cardContainer card;
    FILE* f = fopen(in_path, "rb");
    size_t want = !strcmp(mode, "--work") ? sizeof card : sizeof work + sizeof(vs_menu_containerIndices);
    int ok;

    if (!f || fread(in, 1, want, f) != want) {
        fprintf(stderr, "convert: cannot read %s\n", in_path);
        return 2;
    }
    fclose(f);
    f = fopen(out_path, "wb");
    if (!f)
        return 2;
    if (!strcmp(mode, "--work")) {
        pc_store_from_card(&s, in);
        pc_store_to_work(&s, &work, NULL);
        ok = fwrite(&work, 1, sizeof work, f) == sizeof work;
    } else {
        pc_store_from_work(&s, in, in + sizeof work);
        pc_store_to_card(&s, &card);
        ok = fwrite(&card, 1, sizeof card, f) == sizeof card;
    }
    return fclose(f) == 0 && ok ? 0 : 2;
}

/* ---- the split view's move (pc_ctr_move_one): the original's single transfer, one action ---- */

static unsigned split_seed;
static int split_rand(int n)
{
    split_seed = split_seed * 1103515245u + 12345u;
    return (int)((split_seed >> 8) % (unsigned)n);
}

/* a journey's container and bag: weapons with blades, grips and gems, shields with gems, armor, loose blades and gems,
 * misc stacks of a few ids (a key among them); the bag's first weapon, shield and armor equipped */
static void split_world(void)
{
    int side;
    reset();
    for (side = 0; side < 2; ++side) {
        vs_menu_container* k = side ? &st->gadgetBag : &st->container;
        vs_menu_containerData* d = &k->data;
        int blade = 0, grip = 0, gem = 1, i, n, c;
        n = side ? 1 + split_rand(7) : split_rand(12);
        for (i = 0; i < n; ++i) {
            int slots = 1 + split_rand(3), g0 = split_rand(3) ? gem++ : 0, g1 = slots > 1 && split_rand(2) ? gem++ : 0;
            weapon(k, i, blade++, grip++, g0, g1, slots);
            d->weapons[i].name[0] = 'A' + split_rand(26);
        }
        if (side)
            d->weapons[0].isEquipped = 1;
        n = side ? 1 + split_rand(4) : split_rand(6);
        for (i = 0; i < n; ++i) {
            d->shields[i].base.id = 100 + split_rand(4);
            d->shields[i].base.gemSlots = 1 + split_rand(3);
            if (split_rand(2)) {
                d->shieldGems[i][0] = gem + 1;
                d->gems[gem].id = 272;
                d->gemSet[gem] = (i + 1) | VS_CTR_SET_SHIELD;
                ++gem;
            }
        }
        if (side)
            d->shields[0].isEquipped = 1;
        n = 1 + split_rand(side ? 12 : 20);
        for (i = 0; i < n; ++i)
            d->armor[i].id = 5 + split_rand(9);
        if (side)
            d->armor[0].limb = 1;
        for (i = split_rand(side ? 5 : 9); i > 0; --i) /* loose blades and grips */
            d->blades[blade].id = 3, d->blades[blade].index = blade + 1, ++blade;
        for (i = split_rand(side ? 4 : 9); i > 0; --i)
            d->grips[grip].id = 40, d->grips[grip].gemSlots = 2, d->grips[grip].index = grip + 1, ++grip;
        for (i = split_rand(side ? 12 : 30); i > 0; --i) /* loose gems */
            d->gems[gem].id = 262 + split_rand(4), ++gem;
        n = split_rand(side ? 40 : 60);
        for (i = 0; i < n; ++i) {
            static const int ids[] = { 330, 331, 332, 333, PC_CTR_FIRST_KEY };
            int id = ids[split_rand(5)];
            d->misc[i].id = id;
            d->misc[i].count = id >= PC_CTR_FIRST_KEY ? 1 : 1 + split_rand(100);
            d->misc[i].index = i + 1;
        }
        for (c = 0; c < 7; ++c)
            pc_ctr_defragment(c, k);
    }
}

/* the original's single transfer spelled out state by state (234.c), on the ops alone: the reference */
static int split_reference(const pc_ctr* c, int category, int row)
{
    pc_ctr_actions a;
    u_short* list;
    int i;
    memset(&st->stagedTransfer, 0, sizeof st->stagedTransfer);                 /* vs_menu_containerUpdateItemList(dir): vs_battle_rMemzero x 2 */
    memset(st->itemsToTransfer, 0, sizeof st->itemsToTransfer);
    pc_ctr_misc_count(c);                                        /* vs_items_refreshMiscTransferCount */
    for (i = 0; i < 7; ++i)                                      /* state 1 */
        pc_ctr_defragment(i, c->src);
    pc_ctr_transfer_clean(c);
    if (row < 1 || row > pc_ctr_count(category, &c->src->data))
        return 0;
    pc_ctr_build_actions(c, category, row, &a);                  /* state 6 -> 8 */
    if (!a.enabled[0])
        return 0;
    list = pc_ctr_indices(category, c->src);
    pc_ctr_stage(c, category, list[row - 1] - 1);                /* state 9: Remove / Store */
    for (i = 0; i < 7; ++i)                                      /* state 1 */
        pc_ctr_defragment(i, c->src);
    pc_ctr_transfer_clean(c);
    pc_ctr_commit(c);                                            /* 13 / 14, 15 Yes */
    return 1;
}

/* every record listed once, every listed record there; weapons' and shields' parts point back */
static int split_sound(const vs_menu_container* k, char* why, int size)
{
    const vs_menu_containerData* d = &k->data;
    int c, i, j;
    for (c = 0; c < 7; ++c) {
        u_short* list = pc_ctr_indices(c, (vs_menu_container*)k);
        int listed = 0, have = pc_ctr_count(c, (vs_menu_containerData*)d);
        for (i = 0; i < pc_ctr_slots(c) && list[i]; ++i) {
            if (!pc_ctr_item_id(c, list[i] - 1, (vs_menu_containerData*)d))
                return snprintf(why, size, "category %d lists an empty slot %d", c, list[i]), 0;
            for (j = 0; j < i; ++j)
                if (list[j] == list[i])
                    return snprintf(why, size, "category %d lists slot %d twice", c, list[i]), 0;
            ++listed;
        }
        if (listed != have)
            return snprintf(why, size, "category %d: %d listed, %d held", c, listed, have), 0;
    }
    for (i = 0; i < pc_ctr_slots(0); ++i) {
        if (!d->weaponBlade[i])
            continue;
        if (d->bladeWeapon[d->weaponBlade[i] - 1] != i + 1 || d->gripWeapon[d->weaponGrip[i] - 1] != i + 1)
            return snprintf(why, size, "weapon %d: its blade or grip does not name it", i + 1), 0;
        for (j = 0; j < 3; ++j)
            if (d->weaponGems[i][j] && d->gemSet[d->weaponGems[i][j] - 1] != i + 1)
                return snprintf(why, size, "weapon %d: gem %d not set in it", i + 1, d->weaponGems[i][j]), 0;
    }
    for (i = 0; i < pc_ctr_slots(3); ++i)
        for (j = 0; j < 3; ++j)
            if (d->shields[i].base.id && d->shieldGems[i][j]
                && d->gemSet[d->shieldGems[i][j] - 1] != ((i + 1) | VS_CTR_SET_SHIELD))
                return snprintf(why, size, "shield %d: gem %d not set in it", i + 1, d->shieldGems[i][j]), 0;
    return 1;
}

/* per category the items of both sides (misc: per id, the count) */
static void split_totals(long* t)
{
    int side, c, i;
    memset(t, 0, sizeof(long) * (7 + 0x200));
    for (side = 0; side < 2; ++side) {
        vs_menu_containerData* d = side ? &st->gadgetBag.data : &st->container.data;
        for (c = 0; c < 6; ++c)
            t[c] += pc_ctr_count(c, d);
        for (i = 0; i < pc_ctr_slots(6); ++i)
            if (d->misc[i].id)
                t[7 + (d->misc[i].id & 0x1FF)] += d->misc[i].count;
    }
}

static void test_split_move(void)
{
    static vs_menu_inventoryStorage_t* ref;
    static long before[7 + 0x200], after[7 + 0x200];
    int world, step, moved = 0, refused = 0, why_fail = 0, ref_fail = 0, sound_fail = 0, kept_fail = 0, left_fail = 0,
        enter_fail = 0, count_fail = 0;
    char why[128];
    ref = malloc(sizeof *ref);
    for (world = 0; world < 24; ++world) {
        split_seed = 0x5EED0000u + world;
        split_world();
        for (step = 0; step < 60; ++step) {
            int dir = split_rand(2), category = split_rand(7), n, row, r, rr, src_before;
            pc_ctr c = ctx(dir);
            pc_ctr_actions a;
            n = pc_ctr_count(category, &c.src->data);
            row = n ? 1 + split_rand(n + (step % 9 == 0)) : 1; /* now and then a row past the end */
            split_totals(before);
            memcpy(ref, st, sizeof *st);
            {   /* the reference on a copy: the storage swapped in, then back */
                vs_menu_inventoryStorage_t* mine = st;
                pc_ctr rc;
                st = ref;
                rc = ctx(dir);
                rr = split_reference(&rc, category, row);
                st = mine;
            }
            {   /* what the enter alone writes (a refusal writes no more) */
                static vs_menu_inventoryStorage_t* entered;
                vs_menu_inventoryStorage_t* mine = st;
                pc_ctr ec;
                if (!entered)
                    entered = malloc(sizeof *entered);
                memcpy(entered, st, sizeof *st);
                st = entered;
                ec = ctx(dir);
                pc_ctr_enter(&ec);
                src_before = pc_ctr_count(category, &ec.src->data);
                st = mine;
                r = pc_ctr_move_one(&c, category, row, &a);
                if (!r && memcmp(entered, st, sizeof *st))
                    ++enter_fail;
            }
            if (r != rr || memcmp(ref, st, sizeof *st))
                ++ref_fail;
            if (!r && row >= 1 && row <= n && (a.enabled[0] || a.reason[0] < 0))
                ++why_fail; /* refused: the greyed transfer and its reason */
            split_totals(after);
            if (memcmp(before, after, sizeof before))
                ++kept_fail;
            if (st->itemsToTransfer[0] || pc_ctr_count(0, &st->stagedTransfer) || pc_ctr_count(6, &st->stagedTransfer))
                ++left_fail;
            if (r && category != 6 && pc_ctr_count(category, &c.src->data) != src_before - 1)
                ++count_fail;
            if (!split_sound(&st->container, why, sizeof why) || !split_sound(&st->gadgetBag, why, sizeof why)) {
                if (!sound_fail++)
                    fprintf(stderr, "split: world %d step %d: %s\n", world, step, why);
            }
            moved += r, refused += !r;
        }
    }
    CHECK(!ref_fail, "split: every move writes exactly what the original's single transfer writes (%d differ)", ref_fail);
    CHECK(!enter_fail, "split: a refused move writes only what choosing the direction writes (%d differ)", enter_fail);
    CHECK(!why_fail, "split: a refusal is the greyed Remove / Store with its reason (%d not)", why_fail);
    CHECK(!kept_fail, "split: nothing lost or made: per category and per misc id, both sides together (%d differ)", kept_fail);
    CHECK(!left_fail, "split: nothing left staged after a move (%d)", left_fail);
    CHECK(!count_fail, "split: a move takes one item (with its parts) off the source list (%d not)", count_fail);
    CHECK(!sound_fail, "split: lists and part references stay sound (%d not)", sound_fail);
    CHECK(moved > 200 && refused > 100, "split: the walk both moved and was refused (%d moved, %d refused)", moved, refused);
    /* a sequence of moves is the sequence of single transfers: the same moves run again from the same start, one by one,
     * end in the same bytes (and a move back restores the item's side) */
    split_seed = 0x5EEDF00Du;
    split_world();
    {
        pc_ctr c = ctx(0);
        int n = pc_ctr_count(0, &c.src->data);
        static vs_menu_inventoryStorage_t* start;
        if (!start)
            start = malloc(sizeof *start);
        if (n == 0) {
            weapon(&st->container, 30, 60, 60, 0, 0, 2);
            pc_ctr_defragment(0, &st->container), pc_ctr_defragment(1, &st->container), pc_ctr_defragment(2, &st->container);
        }
        memcpy(start, st, sizeof *st);
        long t0[7 + 0x200], t1[7 + 0x200];
        split_totals(t0);
        c = ctx(0);
        int w0 = pc_ctr_count(0, &st->container.data);
        int bag0 = pc_ctr_count(0, &st->gadgetBag.data);
        int ok = pc_ctr_move_one(&c, 0, 1, NULL); /* the container's first weapon to the bag */
        CHECK(ok == (bag0 < 8), "split: the container's first weapon goes to the bag while it has room (%d, bag %d)", ok, bag0);
        if (ok) {
            pc_ctr b = ctx(1);
            int last = pc_ctr_count(0, &st->gadgetBag.data);
            CHECK(pc_ctr_move_one(&b, 0, last, NULL) == 1, "split: and back from the bag's last row");
            CHECK(pc_ctr_count(0, &st->container.data) == w0 && pc_ctr_count(0, &st->gadgetBag.data) == bag0,
                "split: there and back: the counts as they were");
        }
        split_totals(t1);
        CHECK(!memcmp(t0, t1, sizeof t0), "split: there and back: nothing lost");
    }
    free(ref);
}

int main(int argc, char** argv)
{
    if (argc > 3 && (!strcmp(argv[1], "--work") || !strcmp(argv[1], "--card-from-work")))
        return convert(argv[1], argv[2], argv[3]);
    if (argc > 1 && !strcmp(argv[1], "--layout"))
        return layout();
    if (argc > 2 && !strcmp(argv[1], "--import"))
        return import_check(argv[2]);
    st = calloc(1, sizeof *st);
    /* the classic Sort lists' port-side labels: all capitals like the game's, the SORT criterion shown as what it does */
    CHECK(!strcmp(pc_sort_category_label_classic(), "CATEGORY"), "classic sort list: the SORT criterion reads CATEGORY");
    CHECK(!strcmp(pc_sort_name_label_classic(), "NAME"), "classic sort list: the By name row reads NAME");
    CHECK(!strcmp(pc_sort_name_label(), "Name"), "the modern lists keep their own casing (Name)");
    test_layout();
    test_misc();
    test_weapon_shield();
    test_defragment();
    test_staging();
    test_actions();
    test_sort_discard();
    test_name_sort();
    test_bag();
    test_capacity();
    test_store();
    test_card();
    test_move();
    test_split_move();
    free(st);
    if (failures) {
        fprintf(stderr, "container_ops_probe: %d failure(s)\n", failures);
        return 1;
    }
    printf("container_ops_probe: ok\n");
    return 0;
}
