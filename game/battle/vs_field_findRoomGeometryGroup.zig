//! Looks up an entry in the room's geometry section (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const psx = @import("common").psx;
const geometry = @import("mpd_geometry_group.zig");
const v = @import("views_2842C");

const GeometrySection = extern struct {
    groupCount: i32,
    groups: [0]geometry.Group,
};

/// orig: vs_field_findRoomGeometryGroup (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Returns the address of geometry entry `index` (16 words each, after its count word), or null when there is none.
pub fn vs_field_findRoomGeometryGroup(arg0: c_int) callconv(.c) ?*anyopaque {
    const section = psx.get(v.g.vs_battle_roomData().geometrySection) orelse return null;
    const header: *GeometrySection = @ptrCast(section);
    if (arg0 >= 0 and arg0 < header.groupCount) {
        return @ptrCast(&@as([*]geometry.Group, @ptrCast(&header.groups))[@intCast(arg0)]);
    }
    return null;
}
