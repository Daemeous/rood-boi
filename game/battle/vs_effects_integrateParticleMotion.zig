//! Effect motion integration over a linked list of effect nodes (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c).
const native_math = @import("c_boot_sdk");
const psx = @import("common").psx;
const v = @import("views_5BF94");
const c = @import("c_5BF94");

const ParticleMotionPrefix = extern struct {
    previous: @FieldType(v.func_800D2904_t, "previous"),
    next: @FieldType(v.func_800D2904_t, "next"),
    motion: v.effectMotionState,

    comptime {
        const Node = v.func_800D2904_t;
        if (@offsetOf(@This(), "motion") != @offsetOf(Node, "mass") or
            @offsetOf(@This(), "motion") + @sizeOf(v.effectMotionState) != @offsetOf(Node, "acceleration") + @sizeOf(@FieldType(Node, "acceleration")))
            @compileError("particle motion prefix must match the shared node");
    }
};

/// orig: vs_effects_integrateParticleMotion (pc/src/game/BATTLE/BATTLE.PRG/5BF94.c)
/// Steps every effect node in the list one tick: drag and gravity, then attraction toward its target.
pub fn vs_effects_integrateParticleMotion(node: ?*v.func_800D2904_t) callconv(.c) void {
    const drag: c_int = v.g.vs_effects_particleDrag().*;
    const gravityX: c_int = v.g.vs_effects_particleGravity().x;
    const gravityY: c_int = v.g.vs_effects_particleGravity().y;
    const gravityZ: c_int = v.g.vs_effects_particleGravity().z;

    var cur = node;
    while (cur) |n| {
        const particle: *ParticleMotionPrefix = @ptrCast(n);
        const state = &particle.motion;
        var damping: c_int = @as(c_int, state.mass) -% drag;

        state.vx = @divTrunc(state.vx *% damping +% (state.fx << 12), @as(c_int, state.mass)) +%
            ((gravityX *% @as(c_int, state.gravityScale)) >> 12);
        state.x +%= state.vx;

        state.vy = @divTrunc(state.vy *% damping +% (state.fy << 12), @as(c_int, state.mass)) +%
            ((gravityY *% @as(c_int, state.gravityScale)) >> 12);
        state.y +%= state.vy;

        state.vz = @divTrunc(state.vz *% damping +% (state.fz << 12), @as(c_int, state.mass)) +%
            ((gravityZ *% @as(c_int, state.gravityScale)) >> 12);
        state.z +%= state.vz;

        damping = n.attraction; // the attraction; its target is attractionTarget
        if (damping != 0) {
            var direction: v.VECTOR = undefined;
            direction.vx = @as(c_int, n.attractionTarget[0]) -% (state.x >> 12);
            direction.vy = @as(c_int, n.attractionTarget[1]) -% (state.y >> 12);
            direction.vz = @as(c_int, n.attractionTarget[2]) -% (state.z >> 12);
            if (direction.vx != 0 or direction.vy != 0 or direction.vz != 0) {
                _ = native_math.vs_core_mathNormalizeVectorQ12(@ptrCast(&direction), @ptrCast(&direction));
                direction.vx = (direction.vx *% damping) >> 12;
                direction.vy = (direction.vy *% damping) >> 12;
                direction.vz = (direction.vz *% damping) >> 12;
            }
            state.fx +%= state.ax +% direction.vx;
            state.fy +%= state.ay +% direction.vy;
            state.fz +%= state.az +% direction.vz;
        } else {
            state.fx +%= state.ax;
            state.fy +%= state.ay;
            state.fz +%= state.az;
        }

        cur = psx.get(n.next);
    }
}
