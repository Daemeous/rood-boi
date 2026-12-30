//! The effect trail's renderer (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const v = @import("views_5BF94");
const c = @import("c_5BF94");

export const pc_snapshot_bone_trail_bytes: usize = @sizeOf(v.effectTrailState);

fn spline(t: *v.effectTrailState, comptime side: []const u8, base: c_int, phase: c_int, out: *v.SVECTOR) void {
    const points = &@field(t, side);
    c.vs_battle_splineInterpolate(@ptrCast(&points[@intCast(base & 7)]), @ptrCast(&points[@intCast((base -% 1) & 7)]), @ptrCast(&points[@intCast((base -% 2) & 7)]), @ptrCast(&points[@intCast((base -% 3) & 7)]), phase, @ptrCast(out));
}

/// orig: vs_effects_updateBoneTrail (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// 1: a new trail (its state allocated, the config kept); 2: samples the next pair of points and, from the fourth frame, draws the trail through them in spline segments (vs_effects_drawTrailSegment), returning 0 when its life runs out; 3: life 8; 4: frees it (0).
pub fn vs_effects_updateBoneTrail(node_arg: [*c]v.func_800D4910_t, mode: c_uint, config: c_int) callconv(.c) c_int {
    const node: *v.func_800D4910_t = node_arg;
    var trail: ?*v.effectTrailState = @ptrCast(@alignCast(node.state));
    var result: c_int = 1;
    switch (mode) {
        1 => {
            trail = @ptrCast(@alignCast(@import("common").heap.newR(c, v.effectTrailState)));
            node.state = @ptrCast(trail);
            trail.?.index = 0;
            trail.?.age = 0;
            trail.?.config.value = config;
        },
        2 => {
            const t = trail.?;
            t.index = (t.index +% 1) & 7;
            c.vs_actors_getBoneEndpointByIndex(t.config.bytes[0], t.config.bytes[1], @ptrCast(&t.first[@intCast(t.index)]), 0);
            c.vs_actors_getBoneEndpointByIndex(t.config.bytes[0], t.config.bytes[1], @ptrCast(&t.second[@intCast(t.index)]), 1);
            t.age +%= 1;
            if (t.age >= 4) {
                var segments: c_int = 5;
                if (t.age < 9) {
                    segments = t.age - 3;
                }
                @import("common").gte.setFrame(&v.g.vs_view().viewMatrix);
                spline(t, "first", t.index, -4096, &t.previousFirst);
                spline(t, "second", t.index, -4096, &t.previousSecond);
                var weight: c_int = (segments + 1) * 2; // segments 1..5
                var span: c_int = -2048;
                while (span < 0) : (span += 2048) {
                    spline(t, "first", t.index, span, &t.currentFirst);
                    spline(t, "second", t.index, span, &t.currentSecond);
                    c.vs_effects_drawTrailSegment(@ptrCast(t), @divTrunc(weight, 2), @divTrunc(weight - 1, 2));
                    weight -= 1;
                    t.previousFirst = t.currentFirst;
                    t.previousSecond = t.currentSecond;
                }
                span = 0;
                while (span < segments) : (span += 1) {
                    var phase: c_int = 0;
                    while (phase < 4096) : (phase += 2048) {
                        spline(t, "first", t.index -% span, phase, &t.currentFirst);
                        spline(t, "second", t.index -% span, phase, &t.currentSecond);
                        c.vs_effects_drawTrailSegment(@ptrCast(t), @divTrunc(weight, 2), @divTrunc(weight - 1, 2));
                        weight -= 1;
                        t.previousFirst = t.currentFirst;
                        t.previousSecond = t.currentSecond;
                    }
                }
            }
            if (t.config.bytes[3] != 255) {
                t.config.bytes[3] -%= 1;
            }
            if (t.config.bytes[3] == 0) {
                result = 0;
            }
        },
        3 => trail.?.config.bytes[3] = 8,
        4 => {
            c.vs_main_freeHeapR(trail);
            node.state = null;
            result = 0;
        },
        else => {},
    }
    return result;
}
