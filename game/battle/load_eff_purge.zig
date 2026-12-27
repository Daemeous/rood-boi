//! The effect purge file's load: EFFPURGE's code is linked natively, so its load reads nothing and ends at its next step
//! (pc/src/game/BATTLE/BATTLE.PRG/6F014.c).
const v = @import("views_6F014");
const c = @import("c_6F014");

/// orig: _loadfile (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// The first step starts the load (1: pending), the next ends it (0), as the original's read of the file and its poll did.
fn loadFile() c_int {
    const pending = v.g.vs_effects_moduleLoadPending();
    if (pending.* == 0) {
        if (v.g.vs_effects_resourceReadSlot().* != 0) {
            c.pc_unimplemented("EFFPURGE's load started while an effect file's read was held");
        }
        pending.* = 1;
        return 1;
    }
    pending.* = 0;
    return 0;
}

/// orig: vs_battle_loadEffPurge (pc/src/game/BATTLE/BATTLE.PRG/6F014.c)
/// Starts the effect purge on first call, then queues or completes EFFPURGE.BIN's load; returns 1 while it is pending.
pub fn loadEffPurge() callconv(.c) c_int {
    if (v.g.vs_effects_purgeOverlayLoaded().* == 0) {
        _ = c.vs_content_acquireOverlayWorkspace(2);
        v.g.vs_effects_purgeOverlayLoaded().* = 1;
    }

    return loadFile();
}
