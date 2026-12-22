//! The battle overlay's PLG load step: starts the load of the PLG file into overlay slot 3 and completes it (pc/src/game/BATTLE/BATTLE.PRG/6F014.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_6F014");
const c = @import("c_6F014");

/// orig: _loadfile (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Queues a CD read of `size` bytes of file `asset` into `buf`; once it has loaded, frees the slot and returns 0, else 1.
fn loadFile(asset: c_int, size: c_int, buf: ?*anyopaque) c_int {
    const slot = psx.Global(?*c.vs_main_CdQueueSlot, "vs_effects_resourceReadSlot").ptr();

    if (slot.* == null) {
        slot.* = c.vs_main_allocateAssetSlot(asset, size);
        _ = c.vs_main_cdEnqueue(slot.*, buf);
        return 1;
    }

    if (c.vs_main_cdSlotLoaded(@ptrCast(slot.*.?)) != 0) {
        c.vs_main_openOverlay(asset); // the effect plug-in starts
        _ = c.vs_main_freeCdQueueSlot(slot.*.?);
        slot.* = null;
        return 0;
    }

    return 1;
}

/// orig: vs_effects_updateEffectPluginLoading (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Advances the PLG load by one step: state 1 starts it, states 1 and 2 read the file, and a finished read moves the state to 3.
pub fn vs_effects_updateEffectPluginLoading() callconv(.c) c_int {
    const state: c_uint = v.g._plgLoadState().*;
    // Uninitialised in the original for states other than 0..3; 0 here.
    var ret: c_int = 0;

    // Case 1 falls through to case 2 (written as two tests: a labelled `continue :sw`
    // emits a writable jump table in the engine library's .data).
    if (state == 1) {
        if (v.g.vs_effects_purgeOverlayLoaded().* == 0) {
            _ = c.vs_content_acquireOverlayWorkspace(2);
            v.g.vs_effects_purgeOverlayLoaded().* = psx.conv(i32, state);
        }
    }
    if (state == 1 or state == 2) {
        const ctx = v.g._plgLoadContext();
        ret = loadFile(
            @as(c_int, ctx.asset),
            @as(c_int, ctx.size),
            v.g.vs_overlay_slots()[3],
        );
        if (ret == 0) {
            c.vs_battle_setPlgLoadState(3);
        }
    } else if (state == 0 or state == 3) {
        ret = 0;
    }

    return ret;
}
