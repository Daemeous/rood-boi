//! Stores the flag record vs_field_roomTintState from a 4-byte source (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const psx = @import("common").psx;
const v = @import("views_146C");

/// orig: vs_field_setRoomTint (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Copies the three flag bytes of `arg0` and `arg1` into vs_field_roomTintState; clears vs_field_isRoomTintActive when all are zero.
pub fn vs_field_setRoomTint(arg0: ?*v.D_800F4538_unk58_2, arg1: c_int) callconv(.c) void {
    const src = arg0.?;
    if (src.red == 0 and src.green == 0 and src.blue == 0 and arg1 == 0) {
        v.g.vs_field_isRoomTintActive().* = 0;
        return;
    }
    const rec = v.g.vs_field_roomTintState();
    rec.isActive = 1;
    rec.strength = psx.conv(i16, arg1);
    rec.red = psx.conv(i8, src.red);
    rec.green = psx.conv(i8, src.green);
    rec.blue = psx.conv(i8, src.blue);
}
