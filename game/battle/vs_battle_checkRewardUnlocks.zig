//! Camera and name-window entry at the start of battle, when a locked action is
//! selected or art/ability unlock state requires it (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// Sets the camera to mode 5, closes the window it opens and runs the follow-up call.
fn setCameraMode5() void {
    v.g._cameraMode().* = 5;
    if (v.g.vs_battle_rewardsFollowAction().* != 0) {
        c.vs_actors_playActorActionPose(0, null, 6);
        c.vs_effects_spawnAbilityLearnedEffect();
    }
    c.vs_field_setMovingPlatformsPaused(1);
}

/// orig: vs_battle_checkRewardUnlocks (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Switches to the locked-camera mode when the art/ability or action-unlock check requires it, else runs the common tail.
pub fn vs_battle_checkRewardUnlocks() callconv(.c) void {
    // First state-flag call; the C short-circuits the later two calls on the same expression.
    const flag = c.vs_battle_getStateFlag(0xB6);
    if (flag == 0 or c.vs_battle_getStateFlag(0xB6) == 2 or c.vs_battle_getStateFlag(0xB6) == 3) {
        if (c._isArtOrAbilityUnlocked() != 0) {
            setCameraMode5();
            return;
        }
    }

    const d = v.g.vs_battle_actionState().*.?;
    if (d.selection.actionIndex != 0 and
        psx.getBits(psx.at(v.g.actions(), d.selection.actionIndex), "unlocked") == 0 and
        d.selection.primaryTarget.unk40 == 0 and
        d.defenseContinued == 0 and
        d.selection.primaryTarget.target.targetActor == 0)
    {
        setCameraMode5();
        return;
    }

    c.vs_battle_resumeAfterRewards();
}
