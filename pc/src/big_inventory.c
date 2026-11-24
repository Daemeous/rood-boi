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
