//! Per-tick update of a moving object: advances its position and rotation, wraps the rotation to 12 bits, damps both velocity sets and refreshes its transform (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const psx = @import("common").psx;
const v = @import("views_2842C");
const c = @import("c_2842C");

/// orig: vs_field_stepRoomEffectDampedMotion (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Advances an object by its velocities, wraps its 12-bit rotation, damps both velocity sets and refreshes its transform.
pub fn vs_field_stepRoomEffectDampedMotion(arg0: ?*v.func_80092F74_t) callconv(.c) c_int {
    const self = arg0.?;

    self.positionX +%= @as(c_int, self.velocityX);
    self.positionY +%= @as(c_int, self.velocityY);
    self.positionZ +%= @as(c_int, self.velocityZ);

    self.rotation.vx = psx.conv(i16, @as(c_int, self.rotation.vx) +% @as(c_int, self.angularVelocityX));
    self.rotation.vy = psx.conv(i16, @as(c_int, self.rotation.vy) +% @as(c_int, self.angularVelocityY));
    self.rotation.vz = psx.conv(i16, @as(c_int, self.rotation.vz) +% @as(c_int, self.angularVelocityZ));

    self.rotation.vx = psx.conv(i16, @as(c_int, self.rotation.vx) & 0xFFF);
    self.rotation.vy = psx.conv(i16, @as(c_int, self.rotation.vy) & 0xFFF);
    self.rotation.vz = psx.conv(i16, @as(c_int, self.rotation.vz) & 0xFFF);

    if (self.linearDamping != 0) {
        const k: c_int = @as(c_int, self.linearDamping);
        self.velocityX = psx.conv(i16, @as(c_int, self.velocityX) -% @divTrunc(@as(c_int, self.velocityX) *% k, 16));
        self.velocityY = psx.conv(i16, @as(c_int, self.velocityY) -% @divTrunc(@as(c_int, self.velocityY) *% k, 16));
        self.velocityZ = psx.conv(i16, @as(c_int, self.velocityZ) -% @divTrunc(@as(c_int, self.velocityZ) *% k, 16));
    }

    if (self.angularDamping != 0) {
        const k: c_int = @as(c_int, self.angularDamping);
        self.angularVelocityX = psx.conv(i16, @as(c_int, self.angularVelocityX) -% @divTrunc(@as(c_int, self.angularVelocityX) *% k, 16));
        self.angularVelocityY = psx.conv(i16, @as(c_int, self.angularVelocityY) -% @divTrunc(@as(c_int, self.angularVelocityY) *% k, 16));
        self.angularVelocityZ = psx.conv(i16, @as(c_int, self.angularVelocityZ) -% @divTrunc(@as(c_int, self.angularVelocityZ) *% k, 16));
    }

    c.vs_field_writeRoomEffectTransform(psx.cptr(c.func_80092F74_t, self));
    return 0;
}
