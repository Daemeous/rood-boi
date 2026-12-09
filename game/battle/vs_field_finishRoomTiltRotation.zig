//! Resets a room geometry group's tilt and reverses its swing (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const psx = @import("common").psx;
const geometry = @import("mpd_geometry_group.zig");
const v = @import("views_2842C");

/// orig: vs_field_finishRoomTiltRotation (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Restores the resting angle before reversing the swing record.
pub fn vs_field_finishRoomTiltRotation(arg0: c_int) callconv(.c) void {
    const entry = psx.at(v.g.vs_field_roomEffectInstances(), arg0);
    const temp_a2 = psx.get(entry.currentData).?;
    const base = psx.get(v.g.vs_battle_roomData().geometrySection).?;
    const group = geometry.atOffset(base, temp_a2.geometryOffset);

    if (temp_a2.axis == 2) {
        group.rotationX = temp_a2.restAngle;
    } else {
        group.rotationZ = temp_a2.restAngle;
    }
    const temp_v0: c_int = -%temp_a2.initialVelocity;
    const temp_a1: c_int = temp_a2.startAngle;
    temp_a2.initialVelocity = temp_v0;
    temp_a2.angularVelocity = temp_v0;
    temp_a2.startAngle = temp_a2.restAngle;
    temp_a2.restAngle = temp_a1;
    temp_a2.acceleration = -%temp_a2.acceleration;
}
