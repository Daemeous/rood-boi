//! Clears the camera mode and marks the room as seen (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: func_8006F5CC (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Sets vs_battle_execMode to 1, clears the camera mode and marks the room seen.
pub fn func_8006F5CC() callconv(.c) void {
    v.g.vs_battle_execMode().* = 1;
    v.g._cameraMode().* = 0;
    c._setRoomSeen();
}
