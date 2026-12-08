//! Clears the two battle counters at vs_battle_lootMenuOpened/vs_battle_rewardsFollowAction, then runs vs_battle_setRewardCameraMode
//! (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_beginEventRewardResults (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Resets the two counters at vs_battle_lootMenuOpened and vs_battle_rewardsFollowAction, then calls vs_battle_setRewardCameraMode.
pub fn vs_battle_beginEventRewardResults() callconv(.c) void {
    v.g.vs_battle_lootMenuOpened().* = 0;
    v.g.vs_battle_rewardsFollowAction().* = 0;
    c.vs_battle_setRewardCameraMode();
}
