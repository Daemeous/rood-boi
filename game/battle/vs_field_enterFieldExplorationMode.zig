//! Clears the camera mode and marks the room as seen (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_field_enterFieldExplorationMode (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Sets vs_battle_execMode to 1, clears the camera mode and marks the room seen.
/// orig: vs_field_returnToFieldExploration (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// vs_field_returnToFieldExploration is the same code: the original's wrapper of it (the same body once inlined).
pub fn vs_field_enterFieldExplorationMode() callconv(.c) void {
    v.g.vs_battle_execMode().* = 1;
    v.g._cameraMode().* = 0;
    c._setRoomSeen();
}
