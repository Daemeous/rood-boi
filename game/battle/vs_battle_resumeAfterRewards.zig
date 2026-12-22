//! Resets the camera mode and runs the battle camera follow-up (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_resumeAfterRewards (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Sets the camera mode to 2, runs the camera update, and calls the follow-up when vs_battle_rewardsFollowAction is set.
pub fn vs_battle_resumeAfterRewards() callconv(.c) void {
    v.g._cameraMode().* = 2;
    c.vs_battle_endRewardPause();
    if (v.g.vs_battle_rewardsFollowAction().* != 0) {
        c.vs_actors_restoreActorIdlePose(0);
    }
}
