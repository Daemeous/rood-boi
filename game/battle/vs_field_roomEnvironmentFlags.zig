//! Room section B's workshop-related byte: the value at unk31 (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");

/// orig: vs_field_roomEnvironmentFlags (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Returns byte unk31 of the current room's section B.
pub fn vs_field_roomEnvironmentFlags() callconv(.c) c_int {
    const room = v.g.vs_battle_roomData();
    const section_b = psx.get(room.sectionB).?;
    return @as(c_int, section_b.environmentFlags);
}
