//! The textured face records in room geometry.
const psx = @import("common").psx;

const Uv = extern struct { u: u8, v: u8 };

pub const Polygon = extern struct {
    prefix: [0xf]u8,
    code: u8,
    beforeThirdU: [3]u8,
    thirdU: u8,
    beforeThirdV: [3]u8,
    thirdV: u8,
    first: Uv,
    afterFirst: [2]u8,
    second: Uv,
    textureId: [2]u8,
};

const Quad = extern struct {
    face: Polygon,
    beforeFourthU: [3]u8,
    fourthU: u8,
    beforeFourthV: [3]u8,
    fourthV: u8,
};

pub inline fn at(section: *i32, offset: isize) *Polygon {
    const bytes: [*]u8 = @ptrCast(section);
    return @ptrCast(psx.at(bytes, offset));
}

/// Writes the animated UVs. Triangles end at the texture ID. Quads add two UV bytes in their fourth vertex.
pub fn setUv(p: *Polygon, u: [4]u8, v: [4]u8, du: c_int, dv: c_int) void {
    p.first = .{ .u = trunc(@as(c_int, u[0]) +% du), .v = trunc(@as(c_int, v[0]) +% dv) };
    p.second = .{ .u = trunc(@as(c_int, u[1]) +% du), .v = trunc(@as(c_int, v[1]) +% dv) };
    p.thirdU = trunc(@as(c_int, u[2]) +% du);
    p.thirdV = trunc(@as(c_int, v[2]) +% dv);
    if ((p.code & 0x3C) != 0x34) {
        const quad: *Quad = @fieldParentPtr("face", p);
        quad.fourthU = trunc(@as(c_int, u[3]) +% du);
        quad.fourthV = trunc(@as(c_int, v[3]) +% dv);
    }
}

inline fn trunc(x: c_int) u8 {
    return @truncate(@as(c_uint, @bitCast(x)));
}
