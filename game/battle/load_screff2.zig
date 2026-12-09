//! Loads or releases the SCREFF2 overlay (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const common = @import("common");
const assets = @import("assets");
const psx = common.psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

/// orig: _loadScreff2 (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Nonzero: queues SCREFF2.PRG (4096 bytes) into overlay slot 1 and marks it loading; zero: once the read is done (state 4), frees the slot, clears the mark and waits.
pub fn loadScreff2(load: c_int) callconv(.c) void {
    const p = v.g.vs_effects_screenEffectOverlay().*.?;
    if (load != 0) {
        p.loading = 1;
        psx.put(&p.slot, @as(?*v.vs_main_CdQueueSlot, @ptrCast(c.vs_main_allocateAssetSlot(assets.VS_SCREFF2_PRG_ASSET, 4096))));
        c.vs_main_cdEnqueue(@ptrCast(@alignCast(psx.get(p.slot))), v.g.vs_overlay_slots()[1]);
        return;
    }
    if (c.vs_main_cdSlotLoaded(@ptrCast(psx.get(p.slot).?)) != 0) {
        c.vs_main_freeCdQueueSlot(@ptrCast(@alignCast(psx.get(p.slot))));
        p.loading = 0;
        c.vs_main_wait();
    }
}
