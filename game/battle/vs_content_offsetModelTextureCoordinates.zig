//! Adjusts packed coordinates in model primitives (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c).
const psx = @import("common").psx;

const Coordinates = extern struct {
    u: u8,
    v: u8,

    fn offset(self: *Coordinates, du: c_int, dv: c_int) void {
        self.u = psx.conv(u8, @as(c_int, self.u) +% du);
        self.v = psx.conv(u8, @as(c_int, self.v) +% dv);
    }
};

const Triangle = extern struct {
    header: [10]u8,
    vertices: [3]Coordinates,
};

const Quad = extern struct {
    header: [12]u8,
    vertices: [4]Coordinates,
};

const LitHeader = extern struct {
    prefix: [6]u8,
    firstVertex: Coordinates,
    toCode: [3]u8,
    code: u8,
};

const LitTriangle = extern struct {
    header: LitHeader,
    toVertices: [8]u8,
    vertices: [2]Coordinates,
};

const LitQuad = extern struct {
    header: LitHeader,
    toVertices: [12]u8,
    vertices: [4]Coordinates,
};

/// orig: vs_content_offsetModelTextureCoordinates (pc/src/game/BATTLE/BATTLE.PRG/30DB0.c)
/// Adjusts the coordinates of each packed primitive in the layout selected by mode.
pub fn vs_content_offsetModelTextureCoordinates(buf: ?*anyopaque, entries: c_int, mode: c_int, dr: c_int, dg: c_int) callconv(.c) void {
    if (entries <= 0) return;
    var cursor: [*]u8 = @ptrCast(buf.?);
    var i: c_int = 0;
    while (i < entries) : (i += 1) {
        if (mode == 0) {
            if (cursor[0] == 0x24) {
                const triangle: *Triangle = @ptrCast(cursor);
                for (&triangle.vertices) |*vertex| vertex.offset(dr, dg);
                cursor += @sizeOf(Triangle);
            } else {
                const quad: *Quad = @ptrCast(cursor);
                for (&quad.vertices) |*vertex| vertex.offset(dr, dg);
                cursor += @sizeOf(Quad);
            }
        } else {
            const header: *const LitHeader = @ptrCast(cursor);
            if (header.code == 0x34) {
                const triangle: *LitTriangle = @ptrCast(cursor);
                triangle.header.firstVertex.offset(dr, dg);
                for (&triangle.vertices) |*vertex| vertex.offset(dr, dg);
                cursor += @sizeOf(LitTriangle);
            } else {
                const quad: *LitQuad = @ptrCast(cursor);
                for (&quad.vertices) |*vertex| vertex.offset(dr, dg);
                cursor += @sizeOf(LitQuad);
            }
        }
    }
}
