//! The battle overlay's pending file load: queues or completes the read of
//! vs_battle_pFileLoadContext (pc/src/game/BATTLE/BATTLE.PRG/6F014.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_6F014");
const c = @import("c_6F014");

/// orig: _loadfile (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Queues a CD read of `size` bytes of file `asset` into buf, or at the next call frees its slot (a read is in when it is queued) and reports done.
fn loadFile(asset: c_int, size: c_int, buf: ?*anyopaque) c_int {
    if (v.g.vs_effects_resourceReadSlot().* == 0) {
        const slot = c.vs_main_allocateAssetSlot(asset, size);
        v.g.vs_effects_resourceReadSlot().* = slot;
        c.vs_main_cdEnqueue(slot, buf);
        return 1;
    }

    c.vs_main_freeCdQueueSlot(v.g.vs_effects_resourceReadSlot().*);
    v.g.vs_effects_resourceReadSlot().* = 0;
    return 0;
}

/// orig: vs_effects_loadEffectPackage (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Allocates the file buffer on first use, then loads the battle file queued in vs_battle_pFileLoadContext.
pub fn vs_effects_loadEffectPackage() callconv(.c) c_int {
    const ctx = v.g.vs_battle_pFileLoadContext();
    if (v.g.vs_battle_pfileBuf().* == null) {
        v.g.vs_battle_pfileBuf().* = common.heap.bytesR(c, "effect_package_file", @as(c_uint, ctx.size));
    }
    return loadFile(@as(c_int, ctx.asset), @as(c_int, ctx.size), v.g.vs_battle_pfileBuf().*);
}
