//! Checks whether any of the 24 entries of the battle table at `vs_battle_targetSphere->labels` has its first byte above 1 (pc/src/game/BATTLE/BATTLE.PRG/58578.c).
const v = @import("views_58578");

/// orig: vs_battle_areTargetLabelsSettled (pc/src/game/BATTLE/BATTLE.PRG/58578.c)
/// Returns 0 if any of the 24 entries has `unk0 > 1`, else 1.
pub fn vs_battle_areTargetLabelsSettled() callconv(.c) c_int {
    const table = v.g.vs_battle_targetSphere().*.?;
    var i: usize = 0;
    while (i < 24) : (i += 1) {
        if (table.labels[i].state > 1) {
            return 0;
        }
    }
    return 1;
}
