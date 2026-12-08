//! Battle unit 146C: runs vs_battle_grantPendingAbilityUnlock when the low two bits of vs_effects_effectBusyFlags are clear
//! (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_updateAbilityUnlockDelay (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Calls vs_battle_grantPendingAbilityUnlock when the low two bits of vs_effects_effectBusyFlags are both clear.
pub fn vs_battle_updateAbilityUnlockDelay() callconv(.c) void {
    if ((v.g.vs_effects_effectBusyFlags().* & 3) == 0) {
        c.vs_battle_grantPendingAbilityUnlock();
    }
}
