//! The battle's per-frame wait on a target (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_waitToCommitInitialTarget (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Counts the frames a target is held and closes the wait after 31 of them, or once the chosen target is found.
pub fn vs_battle_waitToCommitInitialTarget() callconv(.c) void {
    const state = v.g.vs_battle_actionState().*.?;
    if (state.isPlayerAction != 0) {
        if (state.selection.primaryTarget.target.targetActor != 0) {
            state.actionSelectionWaitFrames +%= 1;
            if (state.actionSelectionWaitFrames >= 0x1F) {
                c.vs_battle_commitSelectedAction(1);
            }
        } else if (c.vs_battle_updateTargetSelectionMenu(&state.highlightedTargetPreviewIndex) != 0) {
            state.selectedTargetPreviewIndex = state.highlightedTargetPreviewIndex;
            c.vs_battle_commitSelectedAction(1);
        }
    } else {
        c.vs_battle_commitSelectedAction(1);
    }
}
