//! Battle flag setup and a call into vs_battle_openPendingLootRewards (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const c = @import("c_146C");
const v = @import("views_146C");

/// orig: vs_battle_beginPostActionRewards (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Clears vs_battle_lootMenuOpened, sets vs_battle_rewardsFollowAction, then calls vs_battle_openPendingLootRewards.
pub fn vs_battle_beginPostActionRewards() callconv(.c) void {
    v.g.vs_battle_lootMenuOpened().* = 0;
    v.g.vs_battle_rewardsFollowAction().* = 1;
    c.vs_battle_openPendingLootRewards();
}
