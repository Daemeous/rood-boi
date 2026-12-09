//! Stores a byte of a script's argument block in vs_field_roomGeometryDrawMode (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_4A0A8");

/// orig: vs_event_scriptSetRoomGeometryDrawMode (pc/src/game/BATTLE/BATTLE.PRG/4A0A8.c)
/// Stores the second byte of `arg0` in vs_field_roomGeometryDrawMode and returns 0.
pub fn vs_event_scriptSetRoomGeometryDrawMode(arg0: [*c]u8, _: c_short) callconv(.c) c_int {
    v.g.vs_field_roomGeometryDrawMode().* = psx.conv(i32, arg0[1]);
    return 0;
}
