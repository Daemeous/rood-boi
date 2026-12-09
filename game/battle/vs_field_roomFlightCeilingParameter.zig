//! Room section B lookup for the battle room (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const v = @import("views_146C");

/// orig: vs_field_roomFlightCeilingParameter (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Returns the unk56 field of the battle room's section B.
pub fn vs_field_roomFlightCeilingParameter() callconv(.c) c_short {
    return psx.get(v.g.vs_battle_roomData().sectionB).?.opaque56;
}
