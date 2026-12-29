//! Battle-field camera check for the unit at arg0, then the camera's follow or release call (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const common = @import("common");
const MpdTileCell = @import("mpd_tile_cell.zig").MpdTileCell;
const psx = common.psx;
const v = @import("views_146C");
const c = @import("c_146C");

/// orig: vs_field_updateCameraTileConstraint (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Calls vs_field_applyCameraGeometryOcclusion with the camera's slot and distance when the room section's flag is set, else vs_field_clearGeometryOcclusion.
pub fn vs_field_updateCameraTileConstraint(arg0: c_int, arg1: ?*v.func_8006EBF8_t_fields) callconv(.c) void {
    const temp_v0: c_uint = psx.conv(c_uint, c.vs_actors_actorStateFlags(arg0)) & 0x70000;
    var var_a0: u8 = 0;
    var var_a1: u8 = 0;
    var var_a2: c_int = 0;
    if (temp_v0 != 0) {
        var_a2 = psx.conv(c_int, temp_v0 >> 16);
    } else {
        const f = arg1.?;
        var_a0 = psx.getBits(f, "tileX");
        var_a1 = psx.getBits(f, "tileZ");
        var_a2 = @as(c_int, psx.getBits(f, "tileLayer"));
    }

    // Outside the map there is no cell, so nothing of the room is marked as in the camera's way there.
    const room = c.vs_field_collisionCellAt(psx.conv(c_uint, var_a0), psx.conv(c_uint, var_a1), var_a2);
    const tile: ?*align(1) const MpdTileCell = @ptrCast(room);
    if (tile != null and (tile.?.occlusionAndFloorFlags & 1) != 0) {
        const f = arg1.?;
        _ = c.vs_field_applyCameraGeometryOcclusion(
            @as(c_int, psx.getBits(f, "tileX")),
            @as(c_int, psx.getBits(f, "tileZ")),
            @as(c_int, psx.getBits(f, "tileLayer")),
            @intFromBool(v.g.vs_battle_cameraCurrentSpherical().initialDistance == 0x900),
        );
        return;
    }
    c.vs_field_clearGeometryOcclusion();
}
