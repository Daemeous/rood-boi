/* The bigger bag's saving and loading (pc/src/game/BATTLE/BATTLE.PRG/mod/inventory.h for the save's bag,
 * pc/src/bigbag_tail.h + bigbag_file.c for the second half in the store and the bag file), on random bags.
 * A host build like container_ops_probe (-DPC_CONTAINER_OPS_PROBE, the game's record types):
 *
 *     gcc -std=gnu11 -funsigned-char -fsanitize=address,undefined -g -I. -Ipc/src -Ipc/src/ui \
 *         -DPC_CONTAINER_OPS_PROBE -DVS_BIG_INVENTORY=1 -DVS_CALLO pc/tests/big_inventory_probe.c \
 *         pc/src/ui/container_caps.c pc/src/ui/container_store.c pc/src/ui/container_store_file.c \
 *         pc/src/bigbag_file.c -o big_inventory_probe
 *
 * Each item carries a unique tag (a weapon its name, every other item a field the code never changes), and
 * every weapon and shield is described by its parts' tags, so a round trip can be checked whatever slots
 * things end up in. For many random bags (a store of the player's own items beside them):
 *   1. the bag is saved: the save's bag (first half) links only within itself, Ashley's equipped weapon and
 *      armour and Merlose's loadout are in it; the store the save carries is the player's items, then the
 *      second half, every reference sound, and it survives the sidecar's format; the bag file survives its own;
 *   2. what a build without the bigger bag sees: the save's bag plus the store hold everything;
 *   3. loading with the bigger bag: the store is the player's items again, the bag is the bag that was saved;
 *   4. a store that lost the second half (an upstream change): restored from the bag file, nothing doubled;
 *      one that kept only part of it at its end: that part leaves the store, nothing doubled;
 *   5. damaged saves and damaged bag files finish and stay in bounds (ASan). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include "pc/src/game/BATTLE/BATTLE.PRG/func_8006B57C_t.h"

/* the probe has no main.h: the bag's layouts (main.h) */
typedef struct {
    vs_main_inventoryWeapon weapons[8];
    vs_main_inventoryShield shields[8];
    vs_main_inventoryBlade blades[16];
    vs_main_inventoryGrip grips[16];
    vs_main_inventoryArmor armor[16];
    vs_main_inventoryGem gems[48];
    vs_main_inventoryMisc misc[64];
} vs_main_savedInventory_t;
typedef struct {
    vs_main_inventoryWeapon weapons[VS_INVENTORY_WEAPONS];
    vs_main_inventoryShield shields[VS_INVENTORY_SHIELDS];
    vs_main_inventoryBlade blades[VS_INVENTORY_BLADES];
    vs_main_inventoryGrip grips[VS_INVENTORY_GRIPS];
    vs_main_inventoryArmor armor[VS_INVENTORY_ARMOR];
    vs_main_inventoryGem gems[VS_INVENTORY_GEMS];
    vs_main_inventoryMisc misc[VS_INVENTORY_MISC];
} vs_main_inventory_t;

#include "pc/src/game/BATTLE/BATTLE.PRG/mod/inventory.h"
#include "pc/src/bigbag_tail.h"

/* the host side's game hooks */
static unsigned char save_file[0x5C00]; /* stands in for the JSON save's bytes */
int pc_native_save_file_path(int slot, int file, char* out, int size)
{
    (void)slot;
    return snprintf(out, (size_t)size, "big_inventory_probe%d.json", file) < size;
}
static void writeSaveFile(void)
{
    FILE* f = fopen("big_inventory_probe1.json", "wb");
    if (f) {
        fwrite(save_file, 1, sizeof save_file, f);
        fclose(f);
    }
}
void pc_log(const char* text) { (void)text; }
int pc_bigbag_reserve(int c) { return c >= 0 && c < PC_BIGBAG_CATEGORIES ? _bbCaps[c] / 2 : 0; }

static u_int seed = 12345;
static u_int rnd(u_int n)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return n ? seed % n : 0;
}

static int failures;
#define CHECK(cond, ...)                                                                    \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            printf("FAIL line %d: ", __LINE__);                                             \
            printf(__VA_ARGS__);                                                            \
            printf("\n");                                                                   \
            if (++failures > 20)                                                            \
                exit(1);                                                                    \
        }                                                                                   \
    } while (0)

/* ---- Tags ---- */
static int tagOf(_invStore* s, int category, int slot)
{
    switch (category) {
    case _invWeapon:
        return (u_char)s->weapons[slot].name[0] | (u_char)s->weapons[slot].name[1] << 8;
    case _invShield:
        return s->shields[slot].base.material;
    case _invBlade:
        return s->blades[slot].material;
    case _invGrip:
        return s->grips[slot].id;
    case _invArmor:
        return s->armor[slot].material;
    default:
        return s->gems[slot].id;
    }
}

static int nextTag = 1;

/* ---- Making items ---- */
static int freeSlot(_invStore* s, int category, int first, int last)
{
    int tries = 0;
    while (tries++ < 400) {
        int slot = first + rnd(last - first);
        if (!_invOccupied(s, category, slot))
            return slot;
    }
    for (int slot = first; slot < last; ++slot)
        if (!_invOccupied(s, category, slot))
            return slot;
    return -1;
}

static void clearSlot(_invStore* s, int category, int slot)
{
    memset(_invRecord(s, category, slot), 0, _invRecordSize(category));
}

static int addPart(_invStore* s, int category)
{
    int slot = freeSlot(s, category, 0, s->count[category]);
    int tag = nextTag++;
    if (slot < 0)
        return -1;
    switch (category) {
    case _invBlade:
        s->blades[slot].id = 1 + rnd(80);
        s->blades[slot].material = tag;
        break;
    case _invGrip:
        s->grips[slot].id = tag;
        s->grips[slot].gemSlots = rnd(4);
        break;
    default:
        s->gems[slot].id = tag;
        break;
    }
    _invSetIndex(s, category, slot, slot);
    return slot;
}

static void addWeapon(_invStore* s)
{
    int slot = freeSlot(s, _invWeapon, 0, s->count[_invWeapon]);
    int blade, grip, gems, i;
    int tag = nextTag++;
    vs_main_inventoryWeapon* w;
    if (slot < 0)
        return;
    blade = addPart(s, _invBlade);
    if (blade < 0)
        return;
    grip = addPart(s, _invGrip);
    if (grip < 0) {
        clearSlot(s, _invBlade, blade);
        return;
    }
    w = &s->weapons[slot];
    w->blade = blade + 1;
    w->grip = grip + 1;
    w->name[0] = tag;
    w->name[1] = tag >> 8;
    w->gems[3] = rnd(9); /* a QoL weapon slot: must travel with the weapon */
    gems = s->grips[grip].gemSlots;
    for (i = 0; i < gems; ++i) {
        int g = rnd(2) ? addPart(s, _invGem) : -1;
        w->gems[i] = g + 1;
    }
    _invSetIndex(s, _invWeapon, slot, slot);
}

static void addShield(_invStore* s)
{
    int slot = freeSlot(s, _invShield, 0, s->count[_invShield]);
    vs_main_inventoryShield* sh;
    int i;
    if (slot < 0)
        return;
    sh = &s->shields[slot];
    sh->base.id = 1 + rnd(40);
    sh->base.material = nextTag++;
    sh->base.gemSlots = rnd(4);
    for (i = 0; i < sh->base.gemSlots; ++i) {
        int g = rnd(2) ? addPart(s, _invGem) : -1;
        sh->gems[i] = g + 1;
    }
    sh->gems[3] = rnd(256); /* QoL shield slot bits */
    _invSetIndex(s, _invShield, slot, slot);
}

static void addArmor(_invStore* s)
{
    int slot = freeSlot(s, _invArmor, 0, s->count[_invArmor]);
    if (slot < 0)
        return;
    s->armor[slot].id = 1 + rnd(60);
    s->armor[slot].material = nextTag++;
    _invSetIndex(s, _invArmor, slot, slot);
}

/* ---- Checks ---- */

/* Every link inside a bag, both ways */
static void checkLinks(_invStore* s, const char* what)
{
    int i, j;
    for (i = 0; i < s->count[_invWeapon]; ++i) {
        vs_main_inventoryWeapon* w = &s->weapons[i];
        if (!_invOccupied(s, _invWeapon, i))
            continue;
        CHECK(w->blade >= 1 && w->blade <= s->count[_invBlade] && _invOccupied(s, _invBlade, w->blade - 1)
                && s->blades[w->blade - 1].assembledWeaponIndex == i + 1,
            "%s: weapon %d blade %d", what, i + 1, w->blade);
        CHECK(w->grip >= 1 && w->grip <= s->count[_invGrip] && _invOccupied(s, _invGrip, w->grip - 1)
                && s->grips[w->grip - 1].assembledWeaponIndex == i + 1,
            "%s: weapon %d grip %d", what, i + 1, w->grip);
        CHECK(w->index == i + 1, "%s: weapon %d index %d", what, i + 1, w->index);
        for (j = 0; j < 3; ++j)
            if (w->gems[j])
                CHECK(w->gems[j] <= s->count[_invGem] && _invOccupied(s, _invGem, w->gems[j] - 1)
                        && s->gems[w->gems[j] - 1].setItemIndex == i + 1,
                    "%s: weapon %d gem %d", what, i + 1, w->gems[j]);
    }
    for (i = 0; i < s->count[_invShield]; ++i) {
        if (!_invOccupied(s, _invShield, i))
            continue;
        CHECK(s->shields[i].index == i + 1, "%s: shield %d index", what, i + 1);
        for (j = 0; j < 3; ++j) {
            int g = s->shields[i].gems[j];
            if (g)
                CHECK(g <= s->count[_invGem] && _invOccupied(s, _invGem, g - 1)
                        && s->gems[g - 1].setItemIndex == ((i + 1) | 0x80),
                    "%s: shield %d gem %d", what, i + 1, g);
        }
    }
    for (i = 0; i < s->count[_invBlade]; ++i) {
        int o = (u_char)s->blades[i].assembledWeaponIndex;
        if (_invOccupied(s, _invBlade, i) && o)
            CHECK(o <= s->count[_invWeapon] && s->weapons[o - 1].blade == i + 1, "%s: blade %d owner %d", what, i + 1, o);
    }
    for (i = 0; i < s->count[_invGrip]; ++i) {
        int o = s->grips[i].assembledWeaponIndex;
        if (_invOccupied(s, _invGrip, i) && o)
            CHECK(o <= s->count[_invWeapon] && s->weapons[o - 1].grip == i + 1, "%s: grip %d owner %d", what, i + 1, o);
    }
    for (i = 0; i < s->count[_invGem]; ++i) {
        int o = s->gems[i].setItemIndex;
        int ok = 0;
        if (!_invOccupied(s, _invGem, i) || !o)
            continue;
        if (o & 0x80) {
            o &= 0x7F;
            if (o <= s->count[_invShield])
                for (j = 0; j < 3; ++j)
                    ok |= s->shields[o - 1].gems[j] == i + 1;
        } else if (o <= s->count[_invWeapon]) {
            for (j = 0; j < 3; ++j)
                ok |= s->weapons[o - 1].gems[j] == i + 1;
        }
        CHECK(ok, "%s: gem %d owner %d", what, i + 1, s->gems[i].setItemIndex);
    }
}

/* Every reference in a store, both ways (what the store's sidecar and moves rely on) */
static void checkStore(const pc_store* s, const char* what)
{
    int c, i, f;
    for (c = 0; c < PC_BIGBAG_CATEGORIES; ++c) {
        for (i = 0; i < s->count[c]; ++i) {
            const pc_store_item* it = &s->item[c][i];
            for (f = 0; f < _bbRefCount(c); ++f) {
                int t = _bbRefTarget(c, f);
                if (!it->ref[f])
                    continue;
                CHECK(it->ref[f] <= s->count[t], "%s: %d/%d ref %d past %d", what, c, i, f, s->count[t]);
                if (it->ref[f] <= s->count[t]) {
                    const pc_store_item* p = &s->item[t][it->ref[f] - 1];
                    CHECK(p->parent == i + 1 && (t != _bbGem || p->parent_shield == (c == _bbShield)),
                        "%s: %d/%d ref %d: its part names %d", what, c, i, f, p->parent);
                }
            }
        }
    }
}

/* A bag's (or saved bag's) contents, independent of slots: per category the sorted tags; weapons as
 * "tag: blade grip gem gem gem qol", shields "tag: gems qol" */
#define MAXITEMS 2048
typedef struct {
    int n[_invCategories];
    unsigned long long items[_invCategories][MAXITEMS];
} Contents;

static void addContents(Contents* c, _invStore* s)
{
    int k, i, j;
    for (k = 0; k < _invCategories; ++k) {
        for (i = 0; i < s->count[k]; ++i) {
            unsigned long long v;
            if (!_invOccupied(s, k, i))
                continue;
            v = tagOf(s, k, i);
            if (k == _invWeapon) {
                vs_main_inventoryWeapon* w = &s->weapons[i];
                v = v * 100003LL + tagOf(s, _invBlade, w->blade - 1);
                v = v * 100003LL + tagOf(s, _invGrip, w->grip - 1);
                for (j = 0; j < 3; ++j)
                    v = v * 1009 + (w->gems[j] ? tagOf(s, _invGem, w->gems[j] - 1) % 1009 : 0);
                v = v * 11 + w->gems[3];
            } else if (k == _invShield) {
                for (j = 0; j < 3; ++j)
                    v = v * 1009 + (s->shields[i].gems[j] ? tagOf(s, _invGem, s->shields[i].gems[j] - 1) % 1009 : 0);
                v = v * 257 + s->shields[i].gems[3];
            }
            c->items[k][c->n[k]++] = v;
        }
    }
}

/* the same for a store's items from `from` on (the player's own items are not tagged: skipped) */
static void addStoreContents(Contents* out, const pc_store* s, const int* from)
{
    static const int toInv[6] = { _invWeapon, _invBlade, _invGrip, _invShield, _invArmor, _invGem };
    int c, i, j;
    for (c = 0; c < PC_BIGBAG_CATEGORIES; ++c) {
        for (i = from[c]; i < s->count[c]; ++i) {
            const pc_store_item* it = &s->item[c][i];
            unsigned long long v;
#define REC(cat, n) ((const void*)s->item[cat][(n) - 1].rec)
            switch (c) {
            case _bbWeapon: {
                const vs_main_inventoryWeapon* w = (const void*)it->rec;
                v = (u_char)w->name[0] | (u_char)w->name[1] << 8;
                v = v * 100003LL + ((const vs_main_inventoryBlade*)REC(_bbBlade, it->ref[0]))->material;
                v = v * 100003LL + ((const vs_main_inventoryGrip*)REC(_bbGrip, it->ref[1]))->id;
                for (j = 0; j < 3; ++j)
                    v = v * 1009 + (it->ref[2 + j] ? ((const vs_main_inventoryGem*)REC(_bbGem, it->ref[2 + j]))->id % 1009 : 0);
                v = v * 11 + w->gems[3];
                break;
            }
            case _bbShield: {
                const vs_main_inventoryShield* sh = (const void*)it->rec;
                v = sh->base.material;
                for (j = 0; j < 3; ++j)
                    v = v * 1009 + (it->ref[j] ? ((const vs_main_inventoryGem*)REC(_bbGem, it->ref[j]))->id % 1009 : 0);
                v = v * 257 + sh->gems[3];
                break;
            }
            case _bbBlade: v = ((const vs_main_inventoryBlade*)it->rec)->material; break;
            case _bbGrip: v = ((const vs_main_inventoryGrip*)it->rec)->id; break;
            case _bbArmor: v = ((const vs_main_inventoryArmor*)it->rec)->material; break;
            default: v = ((const vs_main_inventoryGem*)it->rec)->id; break;
            }
#undef REC
            out->items[toInv[c]][out->n[toInv[c]]++] = v;
        }
    }
}

static int cmpULL(const void* a, const void* b)
{
    unsigned long long x = *(const unsigned long long*)a, y = *(const unsigned long long*)b;
    return x < y ? -1 : x > y;
}

static int sameContents(Contents* a, Contents* b)
{
    int k, i;
    for (k = 0; k < _invCategories; ++k) {
        qsort(a->items[k], a->n[k], sizeof a->items[k][0], cmpULL);
        qsort(b->items[k], b->n[k], sizeof b->items[k][0], cmpULL);
        if (a->n[k] != b->n[k]) {
            printf("  category %d: %d vs %d items\n", k, a->n[k], b->n[k]);
            return 0;
        }
        for (i = 0; i < a->n[k]; ++i)
            if (a->items[k][i] != b->items[k][i]) {
                printf("  category %d item %d differs\n", k, i);
                return 0;
            }
    }
    return 1;
}

/* Every item listed exactly once in the bag's order lists, without gaps */
static void checkOrder(_invStore* s, const char* what)
{
    int k, i, j;
    for (k = 0; k < _invCategories; ++k) {
        u_char* list = s->order[k];
        int count = 0;
        for (i = 0; i < s->count[k]; ++i) {
            int listed = 0;
            for (j = 0; j < s->count[k]; ++j)
                listed += list[j] == i + 1;
            if (_invOccupied(s, k, i)) {
                CHECK(listed == 1, "%s: category %d slot %d listed %d times", what, k, i + 1, listed);
                ++count;
            } else {
                CHECK(listed == 0, "%s: category %d empty slot %d listed", what, k, i + 1);
            }
        }
        for (i = 0; i < count; ++i)
            CHECK(list[i] != 0, "%s: category %d list has a gap", what, k);
    }
}

static void bagOrder(_invStore* s)
{
    int k, i, n;
    for (k = 0; k < _invCategories; ++k) {
        for (i = 0; i < s->count[k]; ++i)
            s->order[k][i] = 0;
        n = 0;
        for (i = 0; i < s->count[k]; ++i)
            if (_invOccupied(s, k, i))
                s->order[k][n++] = i + 1;
        for (i = n - 1; i > 0; --i) { /* shuffled */
            int j = rnd(i + 1);
            u_char t = s->order[k][i];
            s->order[k][i] = s->order[k][j];
            s->order[k][j] = t;
        }
    }
}

static vs_main_inventory_t bag, bag2;
static vs_main_inventoryIndices_t order, order2;
static vs_main_savedInventory_t savedBag;
static vs_main_savedInventoryIndices_t savedOrder;
static char scratch[sizeof(vs_main_inventory_t) + sizeof(vs_main_inventoryIndices_t)];
static u_char stateFlags[0x440];
static pc_store journey, saved, reloaded;
static pc_bigbag bb, bbRead;
static unsigned char sidecar[8 << 20];

/* the player's own stored items: untagged records, no references (n[] of each) */
static void randomJourney(pc_store* s, int fill)
{
    int c, i;
    pc_store_reset(s);
    s->valid = 1;
    for (c = 0; c < 6; ++c) {
        int n = fill == 3 ? PC_CTR_CAP_MAX - pc_bigbag_reserve(c) : (int)rnd(1 + fill * 40);
        for (i = 0; i < n; ++i) {
            pc_store_item it;
            memset(&it, 0, sizeof it);
            it.rec[4] = 0xEE, it.rec[5] = (unsigned char)i, it.rec[6] = (unsigned char)(i >> 8);
            pc_store_push(s, c, &it);
        }
    }
}

/* the store and bag file a save writes, read back the way a load reads them (the sidecar's and the bag
 * file's formats); returns the save's bag file */
static void saveAndRead(int n)
{
    unsigned long long d1, d2;
    size_t len;
    int ok;
    char path[256];

    vs_inventory_save(&savedBag, &savedOrder, stateFlags, &bag, &order, scratch);
    pc_bigbag_from_bag(&bb, (vs_main_inventory_t*)scratch, (vs_main_inventoryIndices_t*)(scratch + sizeof(vs_main_inventory_t)));
    pc_store_copy(&saved, &journey);
    bb.in_store = pc_bigbag_append(&saved, &bb);
    CHECK(bb.in_store, "case %d: no room in the store for the second half", n);
    checkStore(&saved, "the saved store");
    /* the sidecar's format */
    len = pc_store_serialize(&saved, 77, sidecar, sizeof sidecar);
    CHECK(len <= sizeof sidecar, "sidecar too big");
    CHECK(pc_store_deserialize(&reloaded, sidecar, len, &d1) == 0 && d1 == 77, "case %d: the sidecar refuses the saved store", n);
    /* the bag file's */
    for (size_t i = 0; i < sizeof save_file; ++i)
        save_file[i] = (unsigned char)rnd(256);
    writeSaveFile();
    bb.save_digest = pc_bigbag_save_digest(0, 1, &ok);
    CHECK(ok, "digest");
    CHECK(pc_bigbag_path(0, 1, path, sizeof path) && strstr(path, "big_inventory_probe1.bigbag"), "path %s", path);
    CHECK(pc_bigbag_write(path, &bb), "write");
    CHECK(pc_bigbag_read(path, &bbRead) == 1, "case %d: the bag file does not read back", n);
    d2 = pc_bigbag_save_digest(0, 1, &ok);
    CHECK(bbRead.save_digest == d2, "digest");
    CHECK(memcmp(bbRead.count, bb.count, sizeof bb.count) == 0 && memcmp(bbRead.slot, bb.slot, sizeof bb.slot) == 0
            && memcmp(bbRead.item, bb.item, sizeof bb.item) == 0 && bbRead.in_store == bb.in_store,
        "case %d: the bag file changed on the way", n);
}

static void oneCase(int n)
{
    _invStore b;
    _invStore s;
    Contents before, after;
    int i, k;
    int journeyCount[6];

    /* a bag: anything anywhere, parts in either half */
    nextTag = 1;
    memset(&bag, 0, sizeof bag);
    memset(&order, 0, sizeof order);
    _invBag(&b, &bag, &order);
    for (i = rnd(17); i > 0; --i)
        addWeapon(&b);
    for (i = rnd(17); i > 0; --i)
        addShield(&b);
    for (i = rnd(33); i > 0; --i)
        addArmor(&b);
    for (i = rnd(12); i > 0; --i)
        addPart(&b, _invBlade), addPart(&b, _invGrip), addPart(&b, _invGem);
    _invRelinkParts(&b);
    /* Ashley and Merlose hold things in the second half */
    for (i = b.split[_invWeapon]; i < b.count[_invWeapon]; ++i)
        if (_invOccupied(&b, _invWeapon, i)) {
            b.weapons[i].isEquipped = 1;
            stateFlags[0x400] = 'C';
            stateFlags[0x401] = i + 1;
            stateFlags[0x402] = b.blades[b.weapons[i].blade - 1].id;
            break;
        }
    for (i = b.split[_invArmor]; i < b.count[_invArmor]; ++i)
        if (_invOccupied(&b, _invArmor, i)) {
            b.armor[i].limb = 3;
            break;
        }
    bagOrder(&b);
    checkLinks(&b, "the bag");
    memset(&before, 0, sizeof before);
    addContents(&before, &b);
    randomJourney(&journey, (int)rnd(4));
    for (k = 0; k < 6; ++k)
        journeyCount[k] = journey.count[k];

    /* 1. save */
    saveAndRead(n);
    _invSavedStore(&s, &savedBag);
    checkLinks(&s, "the save's bag");
    {
        int equipped = 0;
        for (i = 0; i < 8; ++i)
            equipped += savedBag.weapons[i].isEquipped && savedBag.weapons[i].blade;
        if (stateFlags[0x401]) {
            CHECK(equipped == 1, "case %d: the equipped weapon is not in the save's bag", n);
            CHECK(stateFlags[0x401] <= 8 && savedBag.weapons[stateFlags[0x401] - 1].isEquipped,
                "case %d: Merlose's loadout didn't follow her weapon (slot %d)", n, stateFlags[0x401]);
        }
    }
    /* 2. a build without the bigger bag: the save's bag + the store's new items = the bag */
    memset(&after, 0, sizeof after);
    addContents(&after, &s);
    addStoreContents(&after, &reloaded, journeyCount);
    CHECK(sameContents(&before, &after), "case %d: without the bigger bag items are lost or doubled", n);

    /* 3. load with it */
    vs_inventory_load(&bag2, &order2, &savedBag, &savedOrder);
    CHECK(pc_bigbag_matches(&reloaded, &bbRead), "case %d: the store does not end with the second half", n);
    pc_bigbag_remove_tail(&reloaded, &bbRead);
    for (k = 0; k < 6; ++k)
        CHECK(reloaded.count[k] == journeyCount[k], "case %d: the store keeps %d of %d", n, reloaded.count[k], journeyCount[k]);
    CHECK(pc_bigbag_to_bag(&bbRead, &bag2, &order2) == 0, "case %d: items left out", n);
    _invBag(&b, &bag2, &order2);
    checkLinks(&b, "the loaded bag");
    checkOrder(&b, "the loaded bag");
    memset(&after, 0, sizeof after);
    addContents(&after, &b);
    CHECK(sameContents(&before, &after), "case %d: save + load lost, doubled or broke items", n);
    if (stateFlags[0x401])
        CHECK(stateFlags[0x401] <= 16 && bag2.weapons[stateFlags[0x401] - 1].blade
                && bag2.blades[bag2.weapons[stateFlags[0x401] - 1].blade - 1].id == stateFlags[0x402],
            "case %d: Merlose's loadout names another weapon after loading", n);

    /* 4. a store without the second half (the sidecar lost, an upstream change): from the bag file */
    pc_store_copy(&reloaded, &journey);
    vs_inventory_load(&bag2, &order2, &savedBag, &savedOrder);
    if (bbRead.count[_bbArmor] || bbRead.count[_bbWeapon])
        CHECK(!pc_bigbag_matches(&reloaded, &bbRead), "case %d: a store without it matches", n);
    pc_bigbag_drop_copies(&reloaded, &bbRead);
    for (k = 0; k < 6; ++k)
        CHECK(reloaded.count[k] == journeyCount[k], "case %d: the player's items were dropped", n);
    pc_bigbag_to_bag(&bbRead, &bag2, &order2);
    _invBag(&b, &bag2, &order2);
    checkLinks(&b, "the bag restored from its file");
    memset(&after, 0, sizeof after);
    addContents(&after, &b);
    CHECK(sameContents(&before, &after), "case %d: restoring from the bag file lost or doubled items", n);
    /* ... and one that kept the first armour of it at its end (a card window cut the rest) */
    if (bbRead.count[_bbArmor] > 1) {
        pc_store_copy(&reloaded, &journey);
        pc_store_push(&reloaded, _bbArmor, &bbRead.item[_bbArmor][0]);
        pc_bigbag_drop_copies(&reloaded, &bbRead);
        CHECK(reloaded.count[_bbArmor] == journeyCount[_bbArmor], "case %d: a copy stayed in the store", n);
    }
    memset(stateFlags, 0, sizeof stateFlags);
}

/* Damaged saves and bag files: random bytes everywhere, links included. Everything must finish and stay in
 * bounds (-fsanitize=address). */
static void damagedCase(void)
{
    u_char* p;
    int i, k;
    char path[256];
    FILE* f;

    for (p = (u_char*)&savedBag, i = 0; i < (int)sizeof savedBag; ++i)
        p[i] = rnd(4) ? 0 : rnd(256);
    for (p = (u_char*)&savedOrder, i = 0; i < (int)sizeof savedOrder; ++i)
        p[i] = rnd(256);
    vs_inventory_load(&bag, &order, &savedBag, &savedOrder);
    for (p = (u_char*)&bag, i = 0; i < (int)sizeof bag; ++i)
        if (!rnd(8))
            p[i] = rnd(256);
    for (p = (u_char*)&order, i = 0; i < (int)sizeof order; ++i)
        if (!rnd(8))
            p[i] = rnd(256);
    randomJourney(&journey, (int)rnd(4));
    vs_inventory_save(&savedBag, &savedOrder, stateFlags, &bag, &order, scratch);
    pc_bigbag_from_bag(&bb, (vs_main_inventory_t*)scratch, (vs_main_inventoryIndices_t*)(scratch + sizeof(vs_main_inventory_t)));
    pc_store_copy(&saved, &journey);
    pc_bigbag_append(&saved, &bb);
    pc_bigbag_matches(&saved, &bb);
    vs_inventory_load(&bag2, &order2, &savedBag, &savedOrder);
    pc_bigbag_to_bag(&bb, &bag2, &order2);
    /* a damaged bag file: it is refused, or what it holds stays in bounds */
    pc_bigbag_path(0, 1, path, sizeof path);
    pc_bigbag_write(path, &bb);
    f = fopen(path, "r+b");
    if (f) {
        unsigned char buf[4096];
        size_t len = fread(buf, 1, sizeof buf, f);
        for (k = rnd(6); k >= 0 && len > 0; --k)
            buf[rnd((u_int)len)] = (unsigned char)rnd(256);
        fseek(f, 0, SEEK_SET);
        fwrite(buf, 1, len, f);
        fclose(f);
    }
    if (pc_bigbag_read(path, &bbRead) == 1) {
        pc_bigbag_matches(&saved, &bbRead);
        pc_bigbag_drop_copies(&saved, &bbRead);
        vs_inventory_load(&bag2, &order2, &savedBag, &savedOrder);
        pc_bigbag_to_bag(&bbRead, &bag2, &order2);
    }
    memset(stateFlags, 0, sizeof stateFlags);
}

int main(void)
{
    int n;
    char path[256];

    for (n = 0; n < 1000; ++n)
        damagedCase();
    printf("PASS: 1000 damaged saves and bag files loaded and saved without hanging\n");
    for (n = 0; n < 3000; ++n)
        oneCase(n);
    pc_bigbag_path(0, 1, path, sizeof path);
    remove(path);
    remove("big_inventory_probe1.json");
    if (failures) {
        printf("FAIL: %d problems\n", failures);
        return 1;
    }
    printf("PASS: bigger bag: 3000 random bags saved and loaded (store + bag file, and from the bag file alone):"
           " nothing lost or doubled, weapons and shields whole, saves whole without it\n");
    return 0;
}
