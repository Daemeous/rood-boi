//! Starts an action: validates it, sets up the context and its cooldown (pc/src/game/BATTLE/BATTLE.PRG/71618.c).
const common = @import("common");
const psx = common.psx;
const v = @import("views_71618");
const RoomOptions = @import("pc/navigation_grid.zig").RoomOptions;
const c = @import("c_71618");

/// orig: vs_battle_aiTryExecuteActionCandidate (pc/src/game/BATTLE/BATTLE.PRG/71618.c)
/// Sets up `action` in `context` and starts its cooldown; returns 1 when the action was started.
pub fn vs_battle_aiTryExecuteActionCandidate(context: ?*v.vs_battle_aiState, action: ?*v.actionCandidateEntry) callconv(.c) c_int {
    if (c.vs_battle_aiCanExecuteActionCandidate(@ptrCast(context), @ptrCast(action)) == 0) return 0;
    c.vs_battle_aiTryEngageActor(@ptrCast(context));
    if (c.vs_battle_aiIsEngagementReady(@ptrCast(context)) == 0) return 0;

    const ctx = context.?;
    const act = action.?;
    ctx.candidate = act;
    v.g.vs_battle_aiCandidateEngagedThisUpdate().* = 1;

    const actor = v.g.vs_actors_actorRecords()[psx.getBits(act, "targetId")];
    if (actor != null and psx.getBits(&actor.?.instance, "locomotionState") != 0) {
        psx.setBits(act, "part", psx.conv(u3, c.vs_battle_aiNextActorRandomMasked(2)));
        psx.setBits(act, "heading", 217);
    }

    c.vs_battle_aiIssueActorCommand(@ptrCast(ctx), 15);
    if (c.vs_battle_aiDoesActionRequireCooldown(@ptrCast(ctx), @ptrCast(act)) != 0) {
        if (ctx.flag13 == 0) {
            const bc = v.g.vs_battle_aiRoomAiState().*.?;
            const options: *const RoomOptions = @ptrCast(bc);
            ctx.minDelay = @truncate(options.defaultActionDelay);
        } else {
            ctx.minDelay = 50;
        }
    }
    return 1;
}
