//! Spends one step of an actor's velocity: moves 1/transitionFrames of its unk34 velocity into its position and counts transitionFrames down (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_3A1A0");

/// orig: vs_actors_stepActorTransitionDisplacement (pc/src/game/BATTLE/BATTLE.PRG/3A1A0.c)
/// Moves 1/transitionFrames of each velocity axis into the position and counts transitionFrames down by one.
pub fn vs_actors_stepActorTransitionDisplacement(arg0: ?*v.D_800F4538_t) callconv(.c) void {
    const actor = arg0.?;

    const stepX: c_int = @divTrunc(@as(c_int, actor.instance.rootMotion.vx), @as(c_int, actor.transitionFrames));
    actor.instance.rootMotion.vx = psx.conv(i16, @as(c_int, actor.instance.rootMotion.vx) -% stepX);
    actor.instance.position.vx = psx.conv(i16, @as(c_int, actor.instance.position.vx) +% stepX);

    const stepY: c_int = @divTrunc(@as(c_int, actor.instance.rootMotion.vy), @as(c_int, actor.transitionFrames));
    actor.instance.rootMotion.vy = psx.conv(i16, @as(c_int, actor.instance.rootMotion.vy) -% stepY);
    actor.instance.position.vy = psx.conv(i16, @as(c_int, actor.instance.position.vy) +% stepY);

    const stepZ: c_int = @divTrunc(@as(c_int, actor.instance.rootMotion.vz), @as(c_int, actor.transitionFrames));
    actor.instance.rootMotion.vz = psx.conv(i16, @as(c_int, actor.instance.rootMotion.vz) -% stepZ);
    actor.instance.position.vz = psx.conv(i16, @as(c_int, actor.instance.position.vz) +% stepZ);

    actor.transitionFrames -%= 1;
}
