//! Copies the eight halfwords of arg1's four-word table into arg0's fields at 0x24..0x32 (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const psx = @import("common").psx;
const v = @import("views_2842C");

/// orig: vs_field_setRoomEffectVelocity (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Copies the eight halfwords of arg1's four-word table into arg0's fields at 0x24..0x32.
pub fn vs_field_setRoomEffectVelocity(arg0: ?*v.func_80092F74_t, arg1: ?*v.vs_field_RoomEffectCommand) callconv(.c) c_int {
    const dst = arg0.?;
    const src = arg1.?;
    dst.velocityX = psx.conv(i16, src.operands[0].u16[0]);
    dst.velocityY = psx.conv(i16, src.operands[0].u16[1]);
    dst.velocityZ = psx.conv(i16, src.operands[1].u16[0]);
    dst.linearDamping = psx.conv(i16, src.operands[1].u16[1]);
    dst.angularVelocityX = psx.conv(i16, src.operands[2].u16[0]);
    dst.angularVelocityY = psx.conv(i16, src.operands[2].u16[1]);
    dst.angularVelocityZ = psx.conv(i16, src.operands[3].u16[0]);
    dst.angularDamping = psx.conv(i16, src.operands[3].u16[1]);
    return 0;
}
