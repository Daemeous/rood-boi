//! The action's flash phase entered (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const c = @import("c_146C");
const v = @import("views_146C");

/// orig: vs_battle_advanceActionEffectPhase (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Sets the camera mode (the action phase) to 6 and clears vs_effects_actionVariant (vs_effects_clearActionEffectMode).
pub fn vs_battle_advanceActionEffectPhase() callconv(.c) void {
    v.g._cameraMode().* = 6;
    c.vs_effects_clearActionEffectMode();
}
