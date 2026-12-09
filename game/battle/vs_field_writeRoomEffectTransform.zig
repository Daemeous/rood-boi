//! Copies a record's position (scaled down by 16) and vector into the block its
//! pointer field names (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const psx = @import("common").psx;
const v = @import("views_2842C");

/// orig: vs_field_writeRoomEffectTransform (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// When the record's flag is non-negative, writes its position (divided by 16) and its vector into the block it points at.
pub fn vs_field_writeRoomEffectTransform(arg0: ?*v.func_80092F74_t) callconv(.c) void {
    const rec = arg0.?;
    if (rec.objectId >= 0) {
        const temp_v1: [*]i32 = @ptrCast(psx.get(rec.sceneEntry).?);
        temp_v1[1] = @divTrunc(rec.positionX, 16);
        temp_v1[2] = @divTrunc(rec.positionY, 16);
        temp_v1[3] = @divTrunc(rec.positionZ, 16);

        temp_v1[4] = rec.rotation.vx;
        temp_v1[5] = rec.rotation.vy;
        temp_v1[6] = rec.rotation.vz;
    }
}
