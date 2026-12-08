//! Clears the byte at offset 0x2C of the battle block at vs_battle_targetSphere, if it is set
//! (pc/src/game/BATTLE/BATTLE.PRG/58578.c).
const v = @import("views_58578");

/// orig: vs_battle_clearSphereTargetCount (pc/src/game/BATTLE/BATTLE.PRG/58578.c)
/// Clears the flag byte at 0x2C of the block in vs_battle_targetSphere when that block is set.
pub fn vs_battle_clearSphereTargetCount() callconv(.c) void {
    if (v.g.vs_battle_targetSphere().*) |block| {
        block.targetCount = 0;
    }
}
