//! Clears the battle state when the current action slot is free (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_waitForActionResolution (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Runs the two cleanup calls once the action slot at the current index reports free.
pub fn vs_battle_waitForActionResolution() callconv(.c) void {
    const d = v.g.vs_battle_actionState().*.?;
    const index: usize = d.queueIndex & 3;
    if (c.vs_battle_aiRebuildActorActionPlans(&d.queue[index]) == 0) {
        _ = c.vs_battle_releaseQueuedActorAttacks();
        _ = c.vs_battle_beginActionTrailFade();
    }
}
