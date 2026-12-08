//! Builds the 33-point menu circle of vertices from the scratchpad basis (pc/src/game/BATTLE/BATTLE.PRG/58578.c).
const fixed_angle = @import("common").fixed_angle;
const sphere_workspace = @import("target_sphere_workspace.zig");
const psx = @import("common").psx;
const v = @import("views_58578");
const c = @import("c_58578");

/// orig: vs_battle_appendSphereCircleVertices (pc/src/game/BATTLE/BATTLE.PRG/58578.c)
/// Writes 33 circle vertices from the scratchpad basis at `angle` into the table from `index`; returns the index after them.
pub fn vs_battle_appendSphereCircleVertices(angle: c_int, index: c_int) callconv(.c) c_int {
    const work = sphere_workspace.get();
    const basis: *[3][3]i16 = &work.basis.circle;
    const sphere = v.g.vs_battle_targetSphere().*.?;
    var idx = index;
    var point: c_int = 0;
    var phase: c_int = angle;
    while (point < 33) : ({
        idx +%= 1;
        phase +%= 128;
        point +%= 1;
    }) {
        const vertex = psx.at(&sphere.points, idx);
        var component: c_int = 0;
        while (component < 3) : (component += 1) {
            const cosine: c_int = fixed_angle.cosineQ12(phase);
            const sine: c_int = fixed_angle.sineQ12(phase);
            const comp: usize = @intCast(component);
            const value: c_int = @as(c_int, basis[0][comp]) +%
                ((@as(c_int, basis[1][comp]) *% cosine) >> 12) +%
                ((@as(c_int, basis[2][comp]) *% sine) >> 12);
            vertex.xyz[comp] = psx.conv(i16, value);
        }
        const flag: c_int = @intFromBool(point != 0);
        vertex.flags = psx.conv(i16, flag);
    }
    return idx;
}
