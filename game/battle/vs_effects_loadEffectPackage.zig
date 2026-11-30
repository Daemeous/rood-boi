//! The battle overlay's pending file load: queues or completes the read of
//! vs_battle_pFileLoadContext (pc/src/game/BATTLE/BATTLE.PRG/6F014.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_6F014");
const c = @import("c_6F014");

/// orig: _loadfile (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Queues a CD read of `size` bytes of file `asset` into buf, or once it has loaded frees its slot and reports done.
fn loadFile(asset: c_int, size: c_int, buf: ?*anyopaque) c_int {
    if (v.g.vs_effects_resourceReadSlot().* == null) {
        const slot: ?*c.vs_main_CdQueueSlot = @ptrCast(c.vs_main_allocateAssetSlot(asset, size));
        v.g.vs_effects_resourceReadSlot().* = @ptrCast(slot);
        c.vs_main_cdEnqueue(@ptrCast(slot), buf);
        return 1;
    }

    const slot = v.g.vs_effects_resourceReadSlot().*.?;
    if (@as(c_int, slot.state) == @as(c_int, c.vs_main_CdQueueStateLoaded)) {
        c.vs_main_freeCdQueueSlot(@ptrCast(slot));
        v.g.vs_effects_resourceReadSlot().* = null;
        return 0;
    }

    return 1;
}

/// orig: vs_effects_loadEffectPackage (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Allocates the file buffer on first use, then loads the battle file queued in vs_battle_pFileLoadContext.
pub fn vs_effects_loadEffectPackage() callconv(.c) c_int {
    const ctx = v.g.vs_battle_pFileLoadContext();
    if (v.g.vs_battle_pfileBuf().* == null) {
        v.g.vs_battle_pfileBuf().* = c.vs_main_allocHeapR(@as(c_uint, ctx.size));
    }
    return loadFile(@as(c_int, ctx.asset), @as(c_int, ctx.size), v.g.vs_battle_pfileBuf().*);
}
