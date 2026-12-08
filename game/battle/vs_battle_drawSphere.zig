//! Builds the scratchpad sine table and draws the two shapes of the shape table
//! (pc/src/game/BATTLE/BATTLE.PRG/58578.c).
const fixed_angle = @import("common").fixed_angle;
const common = @import("common");
const sphere_workspace = @import("target_sphere_workspace.zig");
const psx = common.psx;
const gte = common.gte;
const v = @import("views_58578");
const c = @import("c_58578");
const Wireframe = @import("target_sphere_wireframe.zig").TargetSphereWireframe;

/// orig: vs_battle_drawSphere (pc/src/game/BATTLE/BATTLE.PRG/58578.c)
/// Fills the scratchpad sine table, then projects each shape of the shape table and draws it.
pub fn vs_battle_drawSphere() callconv(.c) void {
    const work = sphere_workspace.get();
    const shapes = &work.volumes;
    var color: c_int = 0x10401;

    const d: *Wireframe = @ptrCast(v.g.vs_battle_targetSphere().* orelse return);

    const sine: [*]i16 = &work.sine;
    var k: usize = 0;
    while (k < 40) : (k += 1) {
        sine[k] = psx.conv(i16, fixed_angle.sineQ12(@as(c_int, @intCast(k)) << 7));
    }

    var i: usize = 0;
    while (i < 2) : ({
        color = 0x10104;
        i += 1;
    }) {
        const shape = &shapes[i];
        shape.* = d.volumes[i];
        c.vs_render_loadFrameViewMatrix();
        const frame = gte.frame();
        const otz = gte.project(&frame, &shape.position).otz;
        d.depth = psx.conv(i16, otz);
        d.cameraYaw = psx.conv(i16, otz >> 16);

        const typ: c_int = switch (@as(c_int, shape.kind)) {
            1 => 0,
            2 => blk: {
                shape.extents[1] = psx.conv(u8, @as(c_int, shape.extents[1]) << 1);
                const mat: *align(1) v.MATRIX = @ptrCast(c.vs_battle_buildSphereVolumeTransform(&shape.extents[0], @as(c_int, shape.angle)));
                var j: usize = 0;
                while (j < 3) : (j += 1) {
                    shape.position[j] = psx.conv(i16, @as(c_int, shape.position[j]) +% (@as(c_int, mat.m[j][1]) >> 1));
                }
                break :blk 1;
            },
            3 => 1,
            4 => blk: {
                shape.extents[3] = psx.conv(u8, @as(c_int, shape.extents[3]) +% 0x80);
                const mat: *align(1) v.MATRIX = @ptrCast(c.vs_battle_buildSphereVolumeTransform(&shape.extents[0], @as(c_int, shape.angle)));
                var j: usize = 0;
                while (j < 3) : (j += 1) {
                    shape.position[j] = psx.conv(i16, @as(c_int, shape.position[j]) +% @as(c_int, mat.m[j][1]));
                }
                break :blk 2;
            },
            5 => 2,
            6 => 3,
            7 => 4,
            else => continue,
        };

        c.vs_battle_buildSphereWireframe(typ);
        c.vs_battle_drawSphereVolumeWireframe(@ptrCast(shape), color);
    }
    c.vs_battle_updateSphereTargetLabels();
}
