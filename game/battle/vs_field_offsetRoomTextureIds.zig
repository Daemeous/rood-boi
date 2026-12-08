//! Applies a texture ID delta to the textured faces of each room geometry group.
const psx = @import("common").psx;

const geometry = @import("mpd_geometry_group.zig");

const RoomGroups = extern struct {
    count: i32,
    groups: [0]geometry.Group,
};

const Face = extern struct {
    vertexData: [30]u8,
    textureId: i16,
};

const Quad = extern struct {
    face: Face,
    fourthVertexData: [8]u8,
};

const FaceBlock = extern struct {
    triangleCount: i32,
    quadCount: i32,
    triangles: [0]Face,
};

/// orig: vs_field_offsetRoomTextureIds (pc/src/game/BATTLE/BATTLE.PRG/146C.c)
pub fn vs_field_offsetRoomTextureIds(delta: c_int, arg1: [*c]c_int) callconv(.c) void {
    const room: *align(1) const RoomGroups = @ptrCast(arg1);
    const words: [*]align(1) c_int = @ptrCast(arg1);
    const groupCount = room.count;
    var i: c_int = 0;
    while (i < groupCount) : (i +%= 1) {
        const group = psx.at(&room.groups, i);
        // The offset was read in words, discarding any low two bits.
        const faces: *align(1) FaceBlock = @ptrCast(psx.at(words, group.dataOffset >> 2));
        const triangleCount = faces.triangleCount;
        const quadCount = faces.quadCount;
        var j: c_int = 0;
        while (j < triangleCount) : (j +%= 1) {
            const triangle = psx.at(&faces.triangles, j);
            triangle.textureId = psx.conv(i16, @as(c_int, triangle.textureId) +% delta);
        }

        const quads: [*]align(1) Quad = @ptrCast(psx.at(&faces.triangles, j));
        j = 0;
        while (j < quadCount) : (j +%= 1) {
            const quad = psx.at(quads, j);
            quad.face.textureId = psx.conv(i16, @as(c_int, quad.face.textureId) +% delta);
        }
    }
}
