//! Checks a battle state window and reports whether a counter is nonzero
//! (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const v = @import("views_5BF94");

/// orig: vs_effects_canStartTrack (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Returns 1 when vs_effects_primaryPhase - 4 is below 2 and vs_effects_trackCount > vs_effects_startedTrackCount and vs_effects_pendingTracks is nonzero, else 0.
/// orig: vs_effects_isScriptedEffectTriggerReady (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// vs_effects_isScriptedEffectTriggerReady is the same code: the original's wrapper of it (the same body once inlined).
pub fn vs_effects_canStartTrack() callconv(.c) c_int {
    var var_a1: c_int = 0;
    if (((v.g.vs_effects_primaryPhase().* -% 4) < 2) and (v.g.vs_effects_trackCount().* > v.g.vs_effects_startedTrackCount().*)) {
        var_a1 = @intFromBool(v.g.vs_effects_pendingTracks().* > 0);
    }
    return var_a1;
}
