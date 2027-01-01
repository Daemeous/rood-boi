/* The bigger bag (VS_BIG_INVENTORY, build_boot.py --big-inventory): the bag and its order lists
 * with the doubled counts of func_8006B57C_t.h. Defined here, natively, so the data-import mover
 * leaves them alone (at their PS1 addresses the original sizes are followed by other data) and
 * the C and the Zig keep reaching them by their names. A main unit: the title screen fills the
 * bag before BATTLE.PRG loads, and an overlay's data would restart with it. Saves keep the
 * original layout (pc/src/game/BATTLE/BATTLE.PRG/mod/inventory.h). */
#include "common.h"
#include "pc/src/game/SLUS_010.40/main.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/func_8006B57C_t.h"

#ifndef VS_BIG_INVENTORY
#error "big_inventory.c is the --big-inventory build's"
#endif

vs_main_inventory_t vs_main_inventory = { 0 };
vs_main_inventoryIndices_t vs_main_inventoryIndices = { 0 };

/* ---- The second half in saves (pc/src/bigbag.h) ---- */

#include "pc/src/bigbag_tail.h"
#include "pc/src/game/BATTLE/BATTLE.PRG/mod/inventory.h"

#include <stdio.h>

static pc_bigbag _pending; /* what the save being written carries, for its bag file */
static int _havePending;
static pc_bigbag _loaded;
static int _loadedLegacy; /* _loaded names the RSAV the JSON save was converted from */
/* the bag put in order by pc_bigbag_capture (vs_inventory_save's scratch: the bag, then its order lists) */
static union {
    unsigned char bytes[sizeof(vs_main_inventory_t) + sizeof(vs_main_inventoryIndices_t)];
    long long align;
} _sorted;
static int _haveSorted;

void pc_bigbag_capture(vs_main_savedInventory_t* bag, vs_main_savedInventoryIndices_t* order,
    unsigned char* scriptFlags)
{
    vs_inventory_save(bag, order, scriptFlags, &vs_main_inventory, &vs_main_inventoryIndices, _sorted.bytes);
    _haveSorted = 1;
}

void pc_bigbag_apply(const vs_main_savedInventory_t* bag, const vs_main_savedInventoryIndices_t* order)
{
    vs_inventory_load(&vs_main_inventory, &vs_main_inventoryIndices, bag, order);
}

const pc_store* pc_bigbag_storage(const pc_store* journey)
{
    if (!_haveSorted)
        return journey;
    _haveSorted = 0;
    return pc_bigbag_save_prepare(
        _sorted.bytes, _sorted.bytes + sizeof(vs_main_inventory_t), (pc_store*)journey);
}

const pc_store* pc_bigbag_auto_storage(const pc_store* journey)
{
    const pc_store* storage = pc_bigbag_storage(journey);
    pc_bigbag_auto_hold(&_pending);
    _havePending = 0; /* (the save menu's only) */
    return storage;
}

int pc_bigbag_reserve(int category)
{
    return category >= 0 && category < PC_BIGBAG_CATEGORIES ? _bbCaps[category] / 2 : 0;
}

pc_store* pc_bigbag_save_prepare(void* sorted, void* order, pc_store* journey)
{
    pc_store* out = journey;

    pc_bigbag_from_bag(&_pending, sorted, order);
    _pending.in_store = 0;
    if (journey != NULL) {
        pc_store* s = pc_bigbag_scratch();
        pc_store_copy(s, journey);
        if (pc_bigbag_append(s, &_pending)) {
            _pending.in_store = 1;
            out = s;
        } else {
            pc_bigbag_log("save: the storage has no room for the bag's second half; it is in the bag file only");
        }
    }
    _havePending = 1;
    return out;
}

void pc_bigbag_saved(int port, int file)
{
    char path[1024];
    int ok;

    if (!_havePending)
        return;
    _havePending = 0;
    _pending.save_digest = pc_bigbag_save_digest(port, file, &ok);
    if (!ok || !pc_bigbag_path(port, file, path, sizeof path)) {
        pc_bigbag_log("save: the save file could not be read back: no bag file written");
        return;
    }
    if (!pc_bigbag_write(path, &_pending))
        pc_bigbag_log("save: the bag file could not be written");
}

/* the bag file of (port, file) when it was written against that save as the card holds it now */
static int _bbLoadFor(int port, int file)
{
    char path[1024];
    unsigned long long digest;
    int ok, r;

    if (!pc_bigbag_path(port, file, path, sizeof path))
        return 0;
    r = pc_bigbag_read(path, &_loaded);
    if (r < 0)
        pc_bigbag_log("load: the bag file is damaged or of another version: the bag's second half is not restored");
    if (r <= 0)
        return 0;
    _loadedLegacy = 0;
    digest = pc_bigbag_save_digest(port, file, &ok);
    if (ok && digest == _loaded.save_digest)
        return 1;
    /* a bag file from before the JSON saves names the RSAV the save was converted from */
    digest = pc_bigbag_legacy_digest(port, file, &ok);
    if (ok && digest == _loaded.save_digest) {
        _loadedLegacy = 1;
        return 1;
    }
    pc_bigbag_log("load: the bag file is for an older save (another build saved since): its items stay in storage");
    return 0;
}

void pc_bigbag_loaded(int port, int file)
{
    pc_store* s = pc_store_resident();
    char line[160];
    int left;

    if (!_bbLoadFor(port, file))
        return;
    if (_loadedLegacy && !(_loaded.in_store && s->valid && pc_bigbag_matches(s, &_loaded))) {
        /* the RSAV is kept beside the JSON when it is converted, and a build without the bag may have saved this
         * JSON since: only a storage that still ends with the second half is taken back, nothing is restored */
        pc_bigbag_log("load: an old bag file and a storage that does not end with its items: they stay in storage");
        return;
    }
    if (_loaded.in_store && s->valid && pc_bigbag_matches(s, &_loaded)) {
        pc_bigbag_remove_tail(s, &_loaded);
    } else if (_loaded.in_store) {
        if (s->valid)
            pc_bigbag_drop_copies(s, &_loaded);
        pc_bigbag_log("load: the storage does not end with the bag's second half: restored from the bag file");
    }
    left = pc_bigbag_to_bag(&_loaded, &vs_main_inventory, &vs_main_inventoryIndices);
    sprintf(line, "load: second half %d weapons, %d blades, %d grips, %d shields, %d armor, %d gems (%d left out)",
        _loaded.count[0], _loaded.count[1], _loaded.count[2], _loaded.count[3], _loaded.count[4], _loaded.count[5],
        left);
    pc_bigbag_log(line);
}

void pc_bigbag_strip(int port, int file)
{
    pc_store* s = pc_store_resident();

    if (_bbLoadFor(port, file) && _loaded.in_store && s->valid && pc_bigbag_matches(s, &_loaded))
        pc_bigbag_remove_tail(s, &_loaded);
}
