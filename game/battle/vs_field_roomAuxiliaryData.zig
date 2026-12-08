//! Battle room data accessor (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const v = @import("views_146C");

/// orig: vs_field_roomAuxiliaryData (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Returns section 6 of the battle room data.
pub fn vs_field_roomAuxiliaryData() callconv(.c) ?*anyopaque {
    return v.g.vs_battle_roomData().section6;
}
