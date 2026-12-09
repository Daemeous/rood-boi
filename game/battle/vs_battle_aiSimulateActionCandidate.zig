//! Builds the target-selection call for a battle action and, when it reports a hit, runs the follow-up at `arg1`
//! (pc/src/game/BATTLE/BATTLE.PRG/74088.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_74088");
const c = @import("c_74088");

/// orig: vs_battle_aiSimulateActionCandidate (pc/src/game/BATTLE/BATTLE.PRG/74088.c)
/// Runs the target check for `source` against `state` (mode 3 also tests the actor's height) and calls vs_battle_aiApplySimulatedActionResults with `arg1` on success.
pub fn vs_battle_aiSimulateActionCandidate(arg0: ?*v.vs_battle_aiState, arg1: ?*anyopaque, arg2: ?*v.func_800DCAA0_t, arg3: c_int) callconv(.c) void {
    const a0 = arg0.?;
    const a2 = arg2.?;
    var sp20: v.SVECTOR = undefined;
    var sp28: v.SVECTOR = undefined;
    const temp_s0: c_int = @as(c_int, psx.getBits(a2, "targetId"));
    var temp_v0: c_int = undefined;

    if (arg3 != 3) {
        temp_v0 = c.vs_battle_previewActionAgainstLimb(
            @as(c_int, psx.getBits(a2, "action")),
            @as(c_int, a0.id),
            temp_s0,
            @as(c_int, psx.getBits(a2, "targetLimb")),
            v.g.vs_battle_aiPlanningWorkspace().*,
        );
    } else {
        const actor = v.g.vs_actors_actorRecords()[@intCast(temp_s0)].?;
        sp28.vx = actor.instance.position.vx;
        sp28.vz = actor.instance.position.vz;
        sp28.vy = psx.conv(i16, @as(c_int, actor.instance.position.vy) -% @as(c_int, psx.getBits(a2, "heightOffset")));
        sp20.vx = sp28.vx;
        sp20.vy = sp28.vy;
        sp20.vz = psx.conv(i16, @as(c_int, sp28.vz) +% psx.conv(c_int, c.vs_gte_rsqrt(a2.distanceSquared)));
        temp_v0 = c.vs_battle_previewActionAgainstActor(
            @as(c_int, psx.getBits(a2, "action")),
            @as(c_int, a0.id),
            temp_s0,
            @as(c_int, psx.getBits(a2, "targetLimb")),
            psx.cptr(c.SVECTOR, &sp20),
            psx.cptr(c.SVECTOR, &sp28),
            v.g.vs_battle_aiPlanningWorkspace().*,
        );
    }
    if (temp_v0 != 0) {
        // arg1: any address, aligned or not (passed through untyped); the call goes through the callee typed with an untyped pointer.
        const apply: *const fn (?*anyopaque) callconv(.c) void = @ptrCast(&c.vs_battle_aiApplySimulatedActionResults);
        apply(arg1);
    }
}
