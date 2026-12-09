//! Builds the menu circle's vertices and advances its shape state (pc/src/game/BATTLE/BATTLE.PRG/58578.c).
const Wireframe = @import("target_sphere_wireframe.zig").TargetSphereWireframe;
const sphere_workspace = @import("target_sphere_workspace.zig");
const psx = @import("common").psx;
const v = @import("views_58578");
const c = @import("c_58578");

/// The battle menu's data block vs_battle_areaMapAndTargetSphereTables (1264 bytes): the target sphere's tables are views into it, at the offsets the old labels had.
fn menuBlock() [*]u8 {
    return @ptrCast(v.g.vs_battle_areaMapAndTargetSphereTables());
}
fn sphereBasis() [*]i16 {
    return @ptrCast(@alignCast(menuBlock() + 0x104)); // D_800EA234: 72 shorts
}
fn sphereVertices() [*]i16 {
    return @ptrCast(@alignCast(menuBlock() + 0x194)); // D_800EA2C4: 186 shorts, negated in place
}
fn sphereStarts() [*]u8 {
    return menuBlock() + 0x308; // vs_battle_sphereShapeCommandStarts: 52 bytes
}
fn sphereCommands() [*]u16 {
    return @ptrCast(@alignCast(menuBlock() + 0x33C)); // vs_battle_sphereWireframeCommands: 218 words
}

/// orig: vs_battle_buildSphereWireframe (pc/src/game/BATTLE/BATTLE.PRG/58578.c)
/// Lays out the menu circle's vertices for `type_` from its command list and records the vertex count.
pub fn vs_battle_buildSphereWireframe(type_: c_int) callconv(.c) void {
    const work = sphere_workspace.get();
    const basis: [*]i16 = &work.basis.flat;
    var index: c_int = 0;
    var i: c_int = 0;
    var j: c_int = 0;
    const sphere = v.g.vs_battle_targetSphere().*.?;
    const wire: *Wireframe = @ptrCast(sphere);

    var shape: c_int = @as(c_int, wire.wirePhase.wireShape);
    if (shape != 0) {
        wire.wirePhase.wireShape = psx.conv(i16, shape -% 1);
    }
    const vertices = &sphere.points;

    if (psx.conv(c_uint, type_) < 3) {
        if (type_ == 0) {
            wire.wirePhase.x = psx.conv(i16, @as(c_int, wire.wirePhase.x) +% (shape +% 1) *% 3);
            wire.wirePhase.z = psx.conv(i16, @as(c_int, wire.wirePhase.z) +% (shape +% 1) *% 11);
        }
        wire.wirePhase.y = psx.conv(i16, @as(c_int, wire.wirePhase.y) +% (shape *% 2 +% 1) *% 7);
        shape +%= type_ *% 16;
    } else {
        shape = type_ +% 0x2D;
    }

    var command: c_int = @as(c_int, psx.at(sphereStarts(), shape).*);
    var count: c_int = @as(c_int, psx.at(sphereStarts(), shape +% 1).*) -% command;
    var cmd_pos: c_int = command;

    while (count > 0) : (count -%= 1) {
        command = @as(c_int, psx.at(sphereCommands(), cmd_pos).*);
        cmd_pos +%= 1;
        switch ((command >> 14) & 3) {
            0 => {
                var s: c_int = (command << 2) & 0x7C;
                const table = sphereBasis();
                i = 0;
                while (i < 3) : (i += 1) {
                    psx.at(basis, i).* = psx.at(table, s).*;
                    s +%= 1;
                }
                i = 4;
                while (i < 11) : (i += 1) {
                    psx.at(basis, i).* = 0;
                }
                j = (command >> 3) & 0x1C;
                i = @as(c_int, psx.at(table, s).*);
                const j5: u5 = @intCast(j);
                psx.at(basis, (@as(c_int, 0x546465) >> j5) & 0xF).* = psx.conv(i16, i);
                psx.at(basis, (@as(c_int, 0x8A998A) >> j5) & 0xF).* = psx.conv(i16, i);
                i = (command >> 9) & 0x1C;
                if (i == 0) i = 0x20;
                index = c.vs_battle_appendSphereArcVertices((command >> 6) & 0x1C, i, index);
            },
            1 => {
                index = c.vs_battle_appendSphereConeVertices(command & 0x3FF, ((command >> 10) & 7) + 1, index);
            },
            2 => {
                var src: c_int = command & 0x3FF;
                const table = sphereVertices();
                command = ((command >> 10) & 7) + 2;
                j = 0;
                while (j < 2) : (j += 1) {
                    i = command;
                    while (i > 0) : (i -= 1) {
                        const vert = psx.at(vertices, index);
                        vert.xyz[0] = psx.at(table, src).*;
                        psx.at(table, src).* = psx.conv(i16, -%@as(c_int, vert.xyz[0]));
                        vert.xyz[1] = psx.at(table, src + 1).*;
                        vert.xyz[2] = psx.at(table, src + 2).*;
                        psx.at(table, src + 2).* = psx.conv(i16, -%@as(c_int, vert.xyz[2]));
                        vert.flags = 1;
                        index +%= 1;
                        src +%= 3;
                    }
                    psx.at(vertices, index -% command).flags = 0;
                    src -%= command *% 3;
                }
            },
            else => {},
        }
    }

    wire.vertexCount = psx.conv(i16, index);
}
