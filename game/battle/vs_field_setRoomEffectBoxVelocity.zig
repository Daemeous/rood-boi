//! Derives the clip extents and display offsets of an actor record from its position and the box in arg1 (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const psx = @import("common").psx;
const v = @import("views_2842C");

/// orig: vs_field_setRoomEffectBoxVelocity (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Computes the per-axis extents at unk24..unk28, clamps them against the box, then writes the display offsets at unk2A..unk32.
pub fn vs_field_setRoomEffectBoxVelocity(arg0: ?*v.func_80092F74_t, arg1: ?*v.vs_field_RoomEffectCommand) callconv(.c) c_int {
    const a = arg0.?;
    const b = arg1.?;
    const span: c_int = b.operands[1].u16[1];

    const x: c_int = @divTrunc(@as(c_int, a.positionX), 16) -% @as(c_int, b.operands[0].s16[0]);
    a.velocityX = psx.conv(i16, span -% (if (x >= 0) x else -%x));

    const y: c_int = @divTrunc(@as(c_int, a.positionY), 16) -% @as(c_int, b.operands[0].s16[1]);
    a.velocityY = psx.conv(i16, span -% (if (y >= 0) y else -%y));

    var z: c_int = @divTrunc(@as(c_int, a.positionZ), 16);
    z -%= @as(c_int, b.operands[1].s16[0]);
    a.velocityZ = psx.conv(i16, span -% (if (z >= 0) z else -%z));

    var d: c_int = @as(c_int, a.velocityX);
    if (d > 0) {
        z = @as(c_int, a.positionX) -% (@as(c_int, b.operands[0].s16[0]) << 4);
        if (z < 0) a.velocityX = psx.conv(i16, -%d);
    } else {
        a.velocityX = 0;
    }

    d = @as(c_int, a.velocityY);
    if (d > 0) {
        if (@as(c_int, a.positionY) -% (@as(c_int, b.operands[0].s16[1]) << 4) < 0) a.velocityY = psx.conv(i16, -%d);
    } else {
        a.velocityY = 0;
    }

    d = @as(c_int, a.velocityZ);
    if (d > 0) {
        if (@as(c_int, a.positionZ) -% (@as(c_int, b.operands[1].s16[0]) << 4) < 0) a.velocityZ = psx.conv(i16, -%d);
    } else {
        a.velocityZ = 0;
    }

    a.velocityX = psx.conv(i16, @divTrunc(@as(c_int, a.velocityX), 4));
    a.velocityY = psx.conv(i16, @divTrunc(@as(c_int, a.velocityY), 4));
    a.velocityZ = psx.conv(i16, @divTrunc(@as(c_int, a.velocityZ), 4));
    a.linearDamping = psx.conv(i16, @as(c_int, b.operands[2].u16[0]) +% 1);
    a.angularVelocityX = psx.conv(i16, (@as(c_int, a.velocityX) & 0x1F) -% 16);
    a.angularVelocityY = psx.conv(i16, (@as(c_int, a.velocityY) & 0x3F) -% 32);
    a.angularVelocityZ = 0;
    a.angularDamping = 0;
    return 0;
}
