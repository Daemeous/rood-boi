//! Opens the ability camera when an art or ability is unlocked or the current battle action is still locked; otherwise runs the plain tail (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_beginPendingAbilityReward (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Picks the ability camera or the plain tail for the battle state in vs_battle_recoveryRewardMode.
pub fn vs_battle_beginPendingAbilityReward() callconv(.c) void {
    switch (v.g.vs_battle_recoveryRewardMode().*) {
        0 => c.vs_battle_beginPostActionMovementWait(),
        2 => {
            if (c._isArtOrAbilityUnlocked() != 0 or blk: {
                const d = v.g.vs_battle_actionState().*.?;
                break :blk d.selection.actionIndex != 0 and
                    psx.getBits(psx.at(v.g.actions(), d.selection.actionIndex), "unlocked") == 0 and
                    d.selection.primaryTarget.unk40 == 0 and
                    d.defenseContinued == 0 and
                    d.selection.primaryTarget.target.targetActor == 0;
            }) {
                v.g._cameraMode().* = 0xD;
                c.vs_actors_playActorActionPose(0, null, 6);
                c.vs_effects_spawnAbilityLearnedEffect();
                c.vs_field_setMovingPlatformsPaused(1);
            } else {
                c.vs_battle_beginPostActionMovementWait();
            }
        },
        else => {
            if (blk: {
                const d = v.g.vs_battle_actionState().*.?;
                break :blk d.selection.actionIndex != 0 and
                    psx.getBits(psx.at(v.g.actions(), d.selection.actionIndex), "unlocked") == 0 and
                    d.selection.primaryTarget.unk40 == 0 and
                    d.defenseContinued == 0 and
                    d.selection.primaryTarget.target.targetActor == 0;
            }) {
                v.g._cameraMode().* = 0xD;
                c.vs_actors_playActorActionPose(0, null, 6);
                c.vs_effects_spawnAbilityLearnedEffect();
                c.vs_field_setMovingPlatformsPaused(1);
            } else {
                c.vs_battle_beginPostActionMovementWait();
            }
        },
    }
}
