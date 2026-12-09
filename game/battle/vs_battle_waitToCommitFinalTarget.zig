//! The battle action wait and finish state machine (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_waitToCommitFinalTarget (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Counts down the action wait, then runs the finish of the action (or the battle end) once the wait ends.
pub fn vs_battle_waitToCommitFinalTarget() callconv(.c) void {
    if (v.g.vs_battle_actionState().*.?.isPlayerAction != 0) {
        if (v.g.vs_battle_actionState().*.?.selection.primaryTarget.target.targetActor != 0) {
            v.g.vs_battle_actionState().*.?.actionSelectionWaitFrames +%= 1;
            if (@as(c_int, v.g.vs_battle_actionState().*.?.actionSelectionWaitFrames) >= 0x1F) {
                v.g.vs_battle_actionState().*.?.selectedTargetPreviewIndex = 0;
                c.vs_battle_commitSelectedAction(2);
            }
        } else if (c.vs_battle_updateTargetSelectionMenu(&v.g.vs_battle_actionState().*.?.highlightedTargetPreviewIndex) != 0) {
            v.g.vs_battle_actionState().*.?.selectedTargetPreviewIndex = v.g.vs_battle_actionState().*.?.highlightedTargetPreviewIndex;
            if (@as(c_int, v.g.vs_battle_actionState().*.?.selectedTargetPreviewIndex) == 0xFF) {
                const action = psx.at(v.g.actions(), v.g.vs_battle_actionState().*.?.selection.actionIndex);
                if (v.g.vs_battle_actionCategoryUsesTargeting()[psx.getBits(action, "category")] != 0) {
                    c.vs_battle_initializeActionTargeting(@as(c_int, v.g.vs_battle_actionState().*.?.selection.actionIndex));
                    return;
                }
                c.vs_battle_clearSphereTargetCount();
                c.vs_battle_clearPrimarySphereVolume();
                c.vs_battle_clearSecondarySphereVolume();
                c.vs_battle_freeTargetSphereState();
                c.vs_battle_returnToBattleActionMenu();
                return;
            }
            c.vs_battle_commitSelectedAction(2);
        }
    } else {
        v.g.vs_battle_actionState().*.?.selectedTargetPreviewIndex = 0;
        c.vs_battle_commitSelectedAction(2);
    }
}
