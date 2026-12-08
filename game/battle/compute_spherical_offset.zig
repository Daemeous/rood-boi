//! Places a point at a yaw, pitch and distance from a base position (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const fixed_angle = @import("common").fixed_angle;
const native_math = @import("c_boot_sdk");
const psx = @import("common").psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: _computeSphericalOffset (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Sets outPosition to basePosition plus the unit vector at angles' yaw and pitch, scaled by its distance.
pub fn computeSphericalOffset(outPosition: ?*v.VECTOR, basePosition: ?*v.VECTOR, angles: ?*v._sphericalValues) callconv(.c) void {
    outPosition.?.vx = fixed_angle.sineQ12(angles.?.yaw);
    outPosition.?.vz = fixed_angle.cosineQ12(angles.?.yaw);
    const sinPitch: c_int = fixed_angle.sineQ12(angles.?.pitch);
    outPosition.?.vy = @divTrunc(sinPitch *% 4096, fixed_angle.cosineQ12(angles.?.pitch));
    _ = native_math.vs_core_mathNormalizeVectorQ12(@ptrCast(outPosition.?), @ptrCast(outPosition.?));
    outPosition.?.vx = outPosition.?.vx *% angles.?.distance +% basePosition.?.vx;
    outPosition.?.vz = outPosition.?.vz *% angles.?.distance +% basePosition.?.vz;
    outPosition.?.vy = outPosition.?.vy *% angles.?.distance +% basePosition.?.vy;
}
