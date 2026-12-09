//! A battle menu's target shape (D2: 58350.s; oracle pc/src/battle_gte.c).
const fixed_angle = @import("common").fixed_angle;
const native_math = @import("c_boot_sdk");
const std = @import("std");
const c = @import("c_battle_gte");
const v = @import("views_battle_gte");
const psx = @import("common").psx;
const gte = @import("common").gte;
const sprite_item = @import("common").sprite_item;

const sphere_workspace = @import("../target_sphere_workspace.zig");
const wireframe = @import("../target_sphere_wireframe.zig");
const TargetVolume = wireframe.TargetVolume;
const TargetSphereWireframe = wireframe.TargetSphereWireframe;

comptime {
    if (@sizeOf(TargetVolume) != @sizeOf(v.func_800C1564_t) or
        @offsetOf(TargetVolume, "angle") != @offsetOf(v.func_800C1564_t, "angle") or
        @offsetOf(TargetVolume, "extents") != @offsetOf(v.func_800C1564_t, "scale") or
        @offsetOf(TargetVolume, "position") != @offsetOf(v.func_800C1564_t, "position") or
        @offsetOf(TargetSphereWireframe, "wirePhase") != @offsetOf(v.D_800EB9B8_t, "wirePhaseA") or
        @offsetOf(TargetSphereWireframe, "vertexCount") != @offsetOf(v.D_800EB9B8_t, "vertexCount"))
        @compileError("target sphere wireframe layout changed");
}

/// orig: vs_battle_drawSphereVolumeWireframe (pc/src/battle_gte.c)
/// Draws the shape `shape` of the battle menu state block (vs_battle_targetSphere): its
/// 0x32-style point list at +0x48 is turned by the shape's scale and rotation
/// (composed at scratchpad 0x398) and projected by the GTE; each point with a
/// nonzero pad draws a segment from the previous point (vs_battle_drawSphereWireLine) with
/// an intensity from the pair's depth. Scratchpad 0x398.. holds the current
/// and previous projected point (SXY, depth / 4).
pub fn drawMenuTargetShape(shape_bytes: [*]u8, color_in: c_uint) callconv(.c) void {
    const work = sphere_workspace.get();
    const block = v.g.vs_battle_targetSphere().*.?;
    const sphere: *TargetSphereWireframe = @ptrCast(block);
    const shape: *align(1) TargetVolume = @ptrCast(shape_bytes);
    var rotation: c.MATRIX = std.mem.zeroes(c.MATRIX);
    const matrix = &rotation;
    const scale = c.vs_battle_buildSphereVolumeTransform(@ptrCast(&shape.extents), shape.angle);
    _ = native_math.vs_core_mathRotationYXZ(@ptrCast(&sphere.wirePhase), @ptrCast(matrix));
    const factor = fixed_angle.cosineQ12(sphere.wirePhase.wireShape << 6);
    var scaling = c.VECTOR{ .vx = factor, .vy = factor, .vz = factor, .pad = 0 };
    gte.scaleRotationColumns(matrix, &scaling);
    _ = c.vs_core_mathMultiplyMatrixIntoRight(scale, matrix);
    c.vs_render_loadFrameViewMatrix();
    const frame = gte.frame();
    // The light matrix (the composed rotation's five words) and the background colour, as the registers took them.
    const light: [5]c_uint = @as(*const [5]c_uint, @ptrCast(matrix)).*;
    const origin: [3]i16 = shape.position[0..3].*;
    const background: [3]c_uint = .{ @bitCast(@as(c_int, origin[0])), @bitCast(@as(c_int, origin[1])), @bitCast(@as(c_int, origin[2])) };
    const color = sprite_item.rgbCode(color_in, 0x44);
    var count: c_uint = @as(c_uint, @as(u16, @bitCast(sphere.vertexCount)));
    const divisor: c_int = @max(shape.extents[0], shape.extents[2]);
    const bias: c_int = @as(c_int, sphere.depth) << 1;
    // The renderer draws the shape as a world object between two game frames (pc/src/draw_items.h): the points, the matrix that turns them, the place, the rules.
    const slot: usize = @min(1, (@intFromPtr(shape) -% @intFromPtr(&work.volumes)) >> 4);
    const world = sprite_item.sphereBegin(slot, shape.kind, @intCast(count), @ptrCast(&block.points), @ptrCast(&light), &origin, divisor, bias, color_in & 0xffffff);
    var index: usize = 0;
    var here: [2]f32 = .{ 0, 0 };
    var before: [2]f32 = .{ 0, 0 };
    const Sample = extern struct { xy: c_uint, depth: c_short, reserved: c_short };
    var previous = Sample{ .xy = light[2], .depth = rotation.m[2][0], .reserved = 0 };
    while (count != 0) {
        count -%= 1;
        const point = psx.at(&block.points, index);
        const ir = gte.lightTransform(&light, &background, &point.xyz); // gte_mvmva(1, 1, 0, 1, 0)
        const flag: c_int = point.flags;
        const projected = gte.project(&frame, &ir); // gte_rtps
        before = here;
        here = gte.lastProjection();
        var current = Sample{ .xy = @bitCast(projected.sxy), .depth = psx.conv(i16, projected.sz >> 2), .reserved = 0 };
        if (flag != 0) {
            const sum = @as(c_int, current.depth) +% previous.depth -% bias;
            // `div $zero` has no zero check: the R3000 then leaves LO = -1 for a non-negative dividend and 1 for a negative one.
            const depth: c_int = if (divisor != 0) @divTrunc(sum, divisor) else if (sum < 0) 1 else -1;
            sprite_item.wireNext(here[0], here[1], before[0], before[1]); // (the segment runs from the current point to the previous one)
            if (world) sprite_item.sphereNext(slot, index, std.math.clamp(0x20 -% depth, 0, 63));
            c.vs_battle_drawSphereWireLine(@ptrCast(&current), @ptrCast(&previous), color -% (@as(c_uint, @bitCast(flag)) << 25), 0x20 -% depth);
            sprite_item.wireClear(); // (a line the depth test sent away made no item: nothing is left for the next one)
        }
        previous = current;
        index += 1;
    }
}
