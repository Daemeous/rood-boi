//! The battle overlay's PLG load step: an effect plug-in's code is linked natively, so its load opens its module (pc/src/game/BATTLE/BATTLE.PRG/6F014.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_6F014");
const c = @import("c_6F014");

/// orig: _loadfile (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// The first step starts the load (1: pending); the next opens the plug-in's module and ends it (0), where the original's poll
/// found its read of the file done.
fn loadFile(asset: c_int) c_int {
    const pending = v.g.vs_effects_moduleLoadPending();
    if (pending.* == 0) {
        if (v.g.vs_effects_resourceReadSlot().* != 0) {
            c.pc_unimplemented("an effect plug-in's load started while an effect file's read was held");
        }
        pending.* = 1;
        return 1;
    }
    c.vs_main_openOverlay(asset); // the effect plug-in starts
    pending.* = 0;
    return 0;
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
        ret = loadFile(v.g._plgLoadAsset().*);
        if (ret == 0) {
            c.vs_battle_setPlgLoadState(3);
        }
    } else if (state == 0 or state == 3) {
        ret = 0;
    }

    return ret;
}
