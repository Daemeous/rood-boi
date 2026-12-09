//! Battle: the per-entry geometry fixup over the table vs_field_roomEffectInstances (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const psx = @import("common").psx;
const v = @import("views_2842C");
const geometry = @import("mpd_geometry_group.zig");

/// orig: vs_field_finishRoomDoorRotation (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Flips entry arg0 of vs_field_roomEffectInstances once: its geometry vertex flag and its record's sign and fields.
pub fn vs_field_finishRoomDoorRotation(arg0: c_int) callconv(.c) void {
    if (arg0 < 0x40) {
        // Signed index: the C does not check arg0 < 0 either.
        const entry = psx.at(v.g.vs_field_roomEffectInstances(), arg0);
        if (entry.kindOrObjectCount == 6) {
            const temp_a2 = psx.get(entry.currentData);
            const a0 = psx.get(v.g.vs_battle_roomData().geometrySection);
            if (entry.isActive != 0) {
                const a2 = temp_a2.?;
                const group = geometry.atOffset(a0.?, a2.geometryOffset);
                group.rotationY = a2.restAngle;
                group.flags |= 0x6000;
                const temp_v0: c_int = -%a2.initialVelocity;
                const temp_a1: c_int = a2.startAngle;
                a2.initialVelocity = temp_v0;
                a2.angularVelocity = temp_v0;
                a2.startAngle = a2.restAngle;
                a2.restAngle = temp_a1;
                a2.acceleration = -%a2.acceleration;
                entry.isActive = 0;
            }
        }
    }
}
