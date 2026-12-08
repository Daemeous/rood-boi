//! The battle's per-frame wait check before its action step runs (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_waitToFilterAreaTargets (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Advances the wait counter while a target is set, else asks vs_battle_updateSphereTargetPosition; runs vs_battle_filterAreaActionTargets once the wait is over.
pub fn vs_battle_waitToFilterAreaTargets() callconv(.c) void {
    const state = v.g.vs_battle_actionState().*.?;
    if (state.isPlayerAction != 0) {
        if (state.selection.primaryTarget.target.targetActor != 0) {
            state.actionSelectionWaitFrames +%= 1;
            const count: c_uint = state.actionSelectionWaitFrames;
            if (count < 0x1F) return;
        } else if (c.vs_battle_updateSphereTargetPosition(psx.cptr(c.SVECTOR, &state.pendingAreaTargetCenter)) == 0) {
            return;
        }
    }
    c.vs_battle_filterAreaActionTargets();
}
