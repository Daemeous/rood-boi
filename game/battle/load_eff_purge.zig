//! The effect purge file's load: queues or completes the read of EFFPURGE.BIN
//! into overlay slot 4 (pc/src/game/BATTLE/BATTLE.PRG/6F014.c).
const common = @import("common");
const assets = @import("assets");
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
    if (c.vs_main_cdSlotLoaded(@ptrCast(slot)) != 0) {
        c.vs_main_freeCdQueueSlot(@ptrCast(slot));
        v.g.vs_effects_resourceReadSlot().* = null;
        return 0;
    }

    return 1;
}

/// orig: vs_battle_loadEffPurge (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Starts the effect purge on first call, then queues or completes EFFPURGE.BIN's load; returns 1 while it is pending.
pub fn loadEffPurge() callconv(.c) c_int {
    if (v.g.vs_effects_purgeOverlayLoaded().* == 0) {
        _ = c.vs_content_acquireOverlayWorkspace(2);
        v.g.vs_effects_purgeOverlayLoaded().* = 1;
    }

    return loadFile(assets.VS_EFFPURGE_BIN_ASSET, 18432, v.g.vs_overlay_slots()[4]);
}
