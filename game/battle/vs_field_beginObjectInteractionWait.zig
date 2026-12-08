//! Sets the battle state word vs_battle_execMode and calls vs_field_pauseFieldForObjectInteraction (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_field_beginObjectInteractionWait (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Stores 0xB in vs_battle_execMode, then calls vs_field_pauseFieldForObjectInteraction.
pub fn vs_field_beginObjectInteractionWait() callconv(.c) void {
    v.g.vs_battle_execMode().* = 0xB;
    c.vs_field_pauseFieldForObjectInteraction();
}
