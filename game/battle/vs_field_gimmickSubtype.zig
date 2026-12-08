//! Reads entry 8 of a battle slot's table, checking its id (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const objectInfo = @import("gimmick_object_info.zig").objectInfo;
const common = @import("common");
const psx = common.psx;
const v = @import("views_30DB0");

/// orig: vs_field_gimmickSubtype (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Returns entry 8's value for slot `arg0`, or -1 when the slot is empty or the entry's id is not 1.
pub fn vs_field_gimmickSubtype(arg0: c_int) callconv(.c) c_int {
    // The C indexes vs_field_gimmickInstances without a bound check: psx.at does the same.
    const temp_a0: *v.D_800F45E0_t = psx.at(v.g.vs_field_gimmickInstances(), arg0).* orelse return -1;
    const entry = objectInfo(temp_a0);
    if (@as(c_int, entry.flags.objectId) != 1) return -1;
    return @as(c_int, entry.subtype);
}
