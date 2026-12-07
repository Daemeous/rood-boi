//! A battle menu's target shape (D2: 58350.s; oracle pc/src/battle_gte.c).
const std = @import("std");
const c = @import("c_battle_gte");
const v = @import("views_battle_gte");
const psx = @import("common").psx;
const pad = @import("common").pad;
const gte = @import("common").gte;
const sprite_item = @import("common").sprite_item;

// Battle_TargetVolume (func_800C1564_t) and the wireframe prefix of
// Battle_TargetSphere. The generated C views still own the shared ABI.
const TargetVolume = extern struct {
    kind: u8,
    reserved: u8,
    angle: i16,
    extents: [4]u8,
    position: [4]i16,
};

const TargetSphereWireframe = extern struct {
    volumes: [2]TargetVolume,
    depth: i16,
    cameraYaw: i16,
    wirePhase: extern struct {
        x: i16,
        y: i16,
        z: i16,
        wireShape: i16,
    },
    targetCount: u8,
    selectedTarget: u8,
    sphereMode: u8,
    reserved: [2]u8,
    targetMode: u8,
    vertexCount: i16,
};

comptime {
    if (@sizeOf(TargetVolume) != @sizeOf(v.func_800C1564_t) or
        @offsetOf(TargetVolume, "angle") != @offsetOf(v.func_800C1564_t, "unk2") or
        @offsetOf(TargetVolume, "extents") != @offsetOf(v.func_800C1564_t, "unk4") or
        @offsetOf(TargetVolume, "position") != @offsetOf(v.func_800C1564_t, "unk8") or
        @offsetOf(TargetSphereWireframe, "wirePhase") != @offsetOf(v.D_800EB9B8_t, "unk24") or
        @offsetOf(TargetSphereWireframe, "vertexCount") != @offsetOf(v.D_800EB9B8_t, "unk32"))
        @compileError("target sphere wireframe layout changed");
}

/// orig: vs_battle_drawSphereVolumeWireframe (pc/src/battle_gte.c)
/// Draws the shape `shape` of the battle menu state block (vs_battle_targetSphere): its
/// 0x32-style point list at +0x48 is turned by the shape's scale and rotation
/// (composed at scratchpad 0x398) and projected by the GTE; each point with a
/// nonzero pad draws a segment from the previous point (func_800C0990) with
/// an intensity from the pair's depth. Scratchpad 0x398.. holds the current
/// and previous projected point (SXY, depth / 4).
pub fn drawMenuTargetShape(shape_bytes: [*]u8, color_in: c_uint) callconv(.c) void {
    const block = v.g.vs_battle_targetSphere().*.?;
    const sphere: *TargetSphereWireframe = @ptrCast(block);
    const shape: *align(1) TargetVolume = @ptrCast(shape_bytes);
    const scratch: [*]u32 = pad.many(u32, 0x398);
    const halves: [*]u16 = @ptrCast(scratch);
    const matrix: [*c]c.MATRIX = @ptrCast(scratch);
    const scale = c.func_800C085C(@ptrCast(&shape.extents), shape.angle);
    _ = c.RotMatrixYXZ_gte(@ptrCast(&sphere.wirePhase), matrix);
    const factor = c.rcos(sphere.wirePhase.wireShape << 6);
    var scaling = c.VECTOR{ .vx = factor, .vy = factor, .vz = factor, .pad = 0 };
    _ = c.ScaleMatrix(matrix, &scaling);
    _ = c.vs_core_mathMultiplyMatrixIntoRight(scale, matrix);
    c.vs_render_loadFrameViewMatrix();
    const frame = gte.frame();
    // The light matrix (the composed rotation's five words) and the background colour, as the registers took them.
    const light: [5]c_uint = .{ scratch[0], scratch[1], scratch[2], scratch[3], scratch[4] };
    const origin: [3]i16 = shape.position[0..3].*;
    const background: [3]c_uint = .{ @bitCast(@as(c_int, origin[0])), @bitCast(@as(c_int, origin[1])), @bitCast(@as(c_int, origin[2])) };
    const color = sprite_item.rgbCode(color_in, 0x44);
    var count: c_uint = @as(c_uint, @as(u16, @bitCast(sphere.vertexCount)));
    const divisor: c_int = @max(shape.extents[0], shape.extents[2]);
    const bias: c_int = @as(c_int, sphere.depth) << 1;
    // The renderer draws the shape as a world object between two game frames (pc/src/draw_items.h): the points, the matrix that turns them, the place, the rules.
    const slot: usize = @min(1, (@intFromPtr(shape) -% @intFromPtr(pad.many(u8, 0x378))) >> 4);
    const world = sprite_item.sphereBegin(slot, shape.kind, @intCast(count), @ptrCast(&block.points), @ptrCast(&light), &origin, divisor, bias, color_in & 0xffffff);
    var index: usize = 0;
    var here: [2]f32 = .{ 0, 0 };
    var before: [2]f32 = .{ 0, 0 };
    while (count != 0) {
        count -%= 1;
        const point = psx.at(&block.points, index);
        const ir = gte.lightTransform(&light, &background, &point.xyz); // gte_mvmva(1, 1, 0, 1, 0)
        const flag: c_int = point.flags;
        const projected = gte.project(&frame, &ir); // gte_rtps
        before = here;
        here = gte.lastProjection();
        scratch[0] = @bitCast(projected.sxy);
        scratch[1] = @bitCast(@as(c_int, @bitCast(projected.sz)) >> 2);
        if (flag != 0) {
            const sum: c_int = @as(c_int, @as(i16, @bitCast(halves[2]))) +% @as(c_int, @as(i16, @bitCast(halves[6]))) -% bias;
            // `div $zero` has no zero check: the R3000 then leaves LO = -1 for a non-negative dividend and 1 for a negative one.
            const depth: c_int = if (divisor != 0) @divTrunc(sum, divisor) else if (sum < 0) 1 else -1;
            sprite_item.wireNext(here[0], here[1], before[0], before[1]); // (the segment runs from the current point to the previous one)
            if (world) sprite_item.sphereNext(slot, index, std.math.clamp(0x20 -% depth, 0, 63));
            c.func_800C0990(@ptrCast(scratch), @ptrCast(scratch + 2), color -% (@as(c_uint, @bitCast(flag)) << 25), 0x20 -% depth);
            sprite_item.wireClear(); // (a line the depth test sent away made no item: nothing is left for the next one)
        }
        var j: usize = 0;
        while (j < 3) : (j += 1) halves[4 + j] = halves[j];
        index += 1;
    }
}
