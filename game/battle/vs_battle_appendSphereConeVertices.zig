//! The circular menu's vertex rings and their scratchpad basis (pc/src/game/BATTLE/BATTLE.PRG/58578.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const sphere_workspace = @import("target_sphere_workspace.zig");
const psx = common.psx;
const v = @import("views_58578");
const c = @import("c_58578");

/// orig: vs_battle_appendSphereConeVertices (pc/src/game/BATTLE/BATTLE.PRG/58578.c)
/// Writes four vertex rings of the circle from `index` into vs_battle_targetSphere and the basis in scratchpad, then returns the next index.
pub fn vs_battle_appendSphereConeVertices(step: c_int, radius: c_int, index: c_int) callconv(.c) c_int {
    const work = sphere_workspace.get();
    const basis: [*]i16 = &work.basis.flat;
    var idx = index;

    const sphere = v.g.vs_battle_targetSphere().*;

    var base: c_int = 0;
    while (base < 0x1000) : (base +%= 0x400) {
        var z: c_int = 0;
        var y: c_int = 0;
        var x: c_int = 0;
        var phase: c_int = base -% step *% 4;
        var point: c_int = 0;
        while (point <= radius) : ({
            idx +%= 1;
            point +%= 1;
            phase +%= step;
        }) {
            const vertex = psx.at(&sphere.?.points, idx);
            vertex.xyz[0] = psx.conv(i16, (x *% fixed_angle.cosineQ12(phase)) >> 12);
            vertex.xyz[1] = psx.conv(i16, y);
            vertex.xyz[2] = psx.conv(i16, (z *% fixed_angle.sineQ12(phase)) >> 12);
            const i: c_int = @intFromBool(point != 0);
            vertex.flags = psx.conv(i16, i);
            x +%= 0x200;
            y -%= 0x200;
            z +%= 0x200;
        }
    }

    // radius <<= 9 in the original; the shifted value is used from here on.
    const r: c_int = radius << 9;

    var i: c_int = 8;
    while (i >= 0) : (i -%= 1) {
        basis[@intCast(i)] = 0;
    }
    basis[1] = psx.conv(i16, -%r);
    basis[3] = psx.conv(i16, r);
    basis[8] = psx.conv(i16, r);
    idx = c.vs_battle_appendSphereCircleVertices(step *% 7, idx);
    if (r >= 5) {
        basis[1] = -0x800;
        basis[3] = 0x800;
        basis[8] = 0x800;
        idx = c.vs_battle_appendSphereCircleVertices(step *% 4, idx);
    }
    return idx;
}
