//! Per-group view matrices of a room (D2: 2EA3C.s; oracle pc/src/boot_sdk.c).
const fixed_angle = @import("common").fixed_angle;
const c = @import("c_boot_sdk");
const common = @import("common");
const psx = common.psx;

const Group = @import("../mpd_geometry_group.zig").Group;

// Field_MpdGeometrySection in the decomp. Group headers immediately follow the count.
const GeometrySection = extern struct {
    groupCount: u32,
    groupHeaders: [0]Group,

    comptime {
        if (@offsetOf(GeometrySection, "groupHeaders") != 4)
            @compileError("MPD geometry group headers must follow the count");
    }
};

/// orig: vs_render_updateRoomGroupTransforms (pc/src/boot_sdk.c)
/// Fills each group's view matrix (the group records of 0x40 bytes after the
/// count word, matrix at +0x20) unless the group's flag 0x100 is set: from the
/// group's position and angles, or for a camera-facing plane (flag 0x400) from
/// the camera-space position with only the rotation entries the original
/// writes (the view's camera angle and far-clip scale).
pub fn roomGroupMatrices(geometry: ?*anyopaque) callconv(.c) void {
    const section: *align(1) GeometrySection = @ptrCast(geometry.?);
    const count = section.groupCount;
    const angle: c_int = common.view.at(c_int, 0x4C).*;
    const scale: c_int = common.view.at(c_int, common.view.far_clip_offset).*;
    const sine: c_int = @as(c_int, @bitCast(@as(c_uint, @bitCast(fixed_angle.sineQ12(angle))) *% @as(c_uint, @bitCast(scale)))) >> 12;
    const cosine: c_int = @as(c_int, @bitCast(@as(c_uint, @bitCast(fixed_angle.cosineQ12(angle))) *% @as(c_uint, @bitCast(scale)))) >> 12;
    if (count > 4096) c.pc_unimplemented("room group count");
    var i: c_uint = 0;
    while (i < count) : (i +%= 1) {
        const group = psx.at(&section.groupHeaders, i);
        const flags = group.flags;
        if (flags & 0x100 != 0) continue;
        const result = @as(*c.MATRIX, @alignCast(&group.viewMatrix));
        if (flags & 0x400 == 0) {
            const position: *c.VECTOR = @ptrCast(@alignCast(&group.position));
            const angles: *c.VECTOR = @ptrCast(@alignCast(&group.rotationX));
            c.vs_render_buildRoomGeometryViewMatrix(position, angles, result);
        } else {
            var zero = c.VECTOR{ .vx = 0, .vy = 0, .vz = 0, .pad = 0 };
            var camera: c.MATRIX = undefined; // filled whole by vs_render_buildRoomGeometryViewMatrix
            c.vs_render_buildRoomGeometryViewMatrix(&zero, &zero, &camera);
            const view = common.gte.viewOf(&camera, common.gte.no_screen);
            const vector = [3]i16{ psx.conv(i16, group.position[0]), psx.conv(i16, group.position[1]), psx.conv(i16, group.position[2]) };
            const moved = common.gte.transform(&view, &vector); // gte_mvmva(1, 0, 0, 0, 0)
            result.m[0][0] = psx.conv(i16, cosine);
            result.m[0][1] = psx.conv(i16, -%sine);
            result.m[1][0] = psx.conv(i16, sine);
            result.m[1][1] = psx.conv(i16, cosine);
            result.m[2][2] = psx.conv(i16, scale);
            result.t[0] = moved.mac[1];
            result.t[1] = moved.mac[2];
            result.t[2] = moved.mac[3];
        }
    }
}
