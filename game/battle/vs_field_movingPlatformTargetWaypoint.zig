//! Room section 12 entry lookup (pc/src/game/BATTLE/BATTLE.PRG/146C.c).
const MovingPlatform = @import("mpd_moving_platform.zig").MovingPlatform;
const common = @import("common");
const psx = common.psx;
const v = @import("views_146C");

/// orig: vs_field_movingPlatformTargetWaypoint (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
/// Returns the address of section 12 entry `arg0` plus its 8-byte header and its 16-byte-scaled extent, or null when the room has no section 12.
pub fn vs_field_movingPlatformTargetWaypoint(arg0: c_int) callconv(.c) ?*anyopaque {
    if (psx.get(v.g.vs_battle_roomData().section12)) |section12| {
        const platforms: [*]MovingPlatform = @ptrCast(section12);
        const platform = psx.at(platforms, arg0);
        return @ptrCast(&platform.waypoints[platform.path.currentWaypoint]);
    }
    return null;
}
