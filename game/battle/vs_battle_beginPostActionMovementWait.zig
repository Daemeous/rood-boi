//! Resets the battle's vs_battle_execMode and camera mode, then calls func_8009E5C4 (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_battle_beginPostActionMovementWait (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Sets vs_battle_execMode to 12, clears the camera mode and calls func_8009E5C4(0).
pub fn vs_battle_beginPostActionMovementWait() callconv(.c) void {
    v.g.vs_battle_execMode().* = 12;
    v.g._cameraMode().* = 0;
    c.func_8009E5C4(0);
}
