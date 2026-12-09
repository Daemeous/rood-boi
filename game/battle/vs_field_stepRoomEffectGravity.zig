//! Advances a falling object one tick: gravity, drag, floor contact and bounce
//! (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_2842C");
const c = @import("c_2842C");

/// orig: vs_field_stepRoomEffectGravity (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Advances the motion one tick; returns 0 once it has come to rest on the floor, else 1.
pub fn vs_field_stepRoomEffectGravity(motion: ?*v.func_80092F74_t) callconv(.c) c_int {
    const m = motion.?;

    m.positionX +%= @as(c_int, m.velocityX);
    m.positionY +%= @as(c_int, m.velocityY);
    m.positionZ +%= @as(c_int, m.velocityZ);
    m.rotation.vx = psx.conv(i16, @as(c_int, m.rotation.vx) +% @as(c_int, m.angularVelocityX));
    m.rotation.vy = psx.conv(i16, @as(c_int, m.rotation.vy) +% @as(c_int, m.angularVelocityY));
    m.rotation.vz = psx.conv(i16, @as(c_int, m.rotation.vz) +% @as(c_int, m.angularVelocityZ));
    m.rotation.vx = psx.conv(i16, @as(c_int, m.rotation.vx) & 0xFFF);
    m.rotation.vy = psx.conv(i16, @as(c_int, m.rotation.vy) & 0xFFF);
    m.rotation.vz = psx.conv(i16, @as(c_int, m.rotation.vz) & 0xFFF);

    // The low 15 bits hold the signed floor height; bit 15 is a collision flag.
    var height: c_int = @as(c_int, c.vs_field_floorHeightAt(@divTrunc(m.positionX, 16), @divTrunc(m.positionZ, 16))) << 17;
    height >>= 17;
    if (height < @divTrunc(m.positionY, 16)) {
        m.rotation.pad +%= 1;
        if (m.rotation.pad < 3 and m.linearDamping > 0) {
            const a2: c_int = @as(c_int, m.linearDamping);
            const absA: c_int = if (a2 >= 0) a2 else -%a2;
            const velocity: c_int = @divTrunc(@as(c_int, m.velocityY), -%(absA +% 2));

            m.positionY = height << 4;
            m.velocityX = psx.conv(i16, @divTrunc(@as(c_int, m.velocityX), 2));
            m.velocityZ = psx.conv(i16, @divTrunc(@as(c_int, m.velocityZ), 2));
            m.angularVelocityX = psx.conv(i16, @divTrunc(@as(c_int, m.angularVelocityX), 2));
            m.angularVelocityY = psx.conv(i16, @divTrunc(@as(c_int, m.angularVelocityY), 2));
            m.angularVelocityZ = psx.conv(i16, @divTrunc(@as(c_int, m.angularVelocityZ), 2));
            m.velocityY = psx.conv(i16, velocity);
        } else {
            m.rotation.pad = 0;
            return 0;
        }
    }

    if (m.linearDamping != 0) {
        m.velocityX = psx.conv(i16, @as(c_int, m.velocityX) -% @divTrunc(@as(c_int, m.velocityX) *% @as(c_int, m.linearDamping), 16));
        m.velocityZ = psx.conv(i16, @as(c_int, m.velocityZ) -% @divTrunc(@as(c_int, m.velocityZ) *% @as(c_int, m.linearDamping), 16));
    }
    m.velocityY = psx.conv(i16, @as(c_int, m.velocityY) +% 16);

    if (m.angularDamping != 0) {
        m.angularVelocityX = psx.conv(i16, @as(c_int, m.angularVelocityX) -% @divTrunc(@as(c_int, m.angularVelocityX) *% @as(c_int, m.angularDamping), 16));
        m.angularVelocityY = psx.conv(i16, @as(c_int, m.angularVelocityY) -% @divTrunc(@as(c_int, m.angularVelocityY) *% @as(c_int, m.angularDamping), 16));
        m.angularVelocityZ = psx.conv(i16, @as(c_int, m.angularVelocityZ) -% @divTrunc(@as(c_int, m.angularVelocityZ) *% @as(c_int, m.angularDamping), 16));
    }

    c.vs_field_writeRoomEffectTransform(psx.cptr(c.func_80092F74_t, m));
    return 1;
}
