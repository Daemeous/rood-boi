//! Swaps paired bytes in the two entry tables of a room section block (pc/src/game/BATTLE/BATTLE.PRG/2842C.c).
const psx = @import("common").psx;
const geometry = @import("mpd_geometry_group.zig");
const v = @import("views_2842C");
const c = @import("c_2842C");

const PolygonBlock = extern struct {
    triangleCount: i32,
    quadCount: i32,
    triangles: [0]v.vs_field_MpdTriangleColorView,
};

/// orig: vs_field_swapRoomGeometryRedGreen (pc/src/game/BATTLE/BATTLE.PRG/2842C.c)
/// Swaps the byte pairs of the two tables in the room section block that `vs_field_findRoomGeometryGroup(arg0)` locates.
pub fn vs_field_swapRoomGeometryRedGreen(arg0: c_int) callconv(.c) void {
    // C reads the base before calling vs_field_findRoomGeometryGroup.
    const base: [*c]u8 = @ptrCast(psx.get(v.g.vs_battle_roomData().geometrySection));
    const entry: *align(1) const geometry.Group = @ptrCast(c.vs_field_findRoomGeometryGroup(arg0) orelse return);
    const block: *align(1) PolygonBlock = @ptrCast(base + @as(u32, @bitCast(entry.dataOffset)));
    const triangleCount = block.triangleCount;
    const quadCount = block.quadCount;
    var t: [*]align(1) v.vs_field_MpdTriangleColorView = @ptrCast(&block.triangles);
    var i: c_int = 0;
    while (i < triangleCount) : (i +%= 1) {
        const tmp0 = t[0].red1;
        t[0].red1 = t[0].green1;
        t[0].green1 = tmp0;
        const tmp1 = t[0].red2;
        t[0].red2 = t[0].green2;
        t[0].green2 = tmp1;
        const tmp2 = t[0].red3;
        t[0].red3 = t[0].green3;
        t[0].green3 = tmp2;
        t += 1;
    }
    var q: [*]align(1) v.vs_field_MpdQuadColorView = @ptrCast(t);
    i = 0;
    while (i < quadCount) : (i +%= 1) {
        const tmp0 = q[0].red1;
        q[0].red1 = q[0].green1;
        q[0].green1 = tmp0;
        const tmp1 = q[0].red2;
        q[0].red2 = q[0].green2;
        q[0].green2 = tmp1;
        const tmp2 = q[0].red3;
        q[0].red3 = q[0].green3;
        q[0].green3 = tmp2;
        const tmp3 = q[0].red4;
        q[0].red4 = q[0].green4;
        q[0].green4 = tmp3;
        q += 1;
    }
}
